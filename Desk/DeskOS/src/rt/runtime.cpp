// Mini-app runtime. See runtime.h for the guarantees.
//
// longjmp safety: Lua (compiled as C) reports errors with longjmp. Every
// binding below is written C-style: no local objects with destructors, and
// every resource that must be released (FILE*, buffers) is owned by Internal
// and released by the host after the protected call returns.

#include "runtime.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

extern "C" {
#include "../lua/lauxlib.h"
#include "../lua/lua.h"
#include "../lua/lualib.h"
}

#include "../core/paths.h"
#include "../core/float_math.h"

namespace rt {

namespace {

constexpr uint32_t kMemMin = 24 * 1024;
constexpr uint32_t kMemMax = 128 * 1024;
constexpr uint32_t kStoreMax = 32 * 1024;
constexpr size_t kScriptMax = 128 * 1024;
constexpr size_t kStoreValueMax = 1024;
constexpr int kStoreKeysMax = 128;
constexpr size_t kLineBuf = 2 * kStoreValueMax + 64;
constexpr int kModulesMax = 16;
constexpr int kLogPerSecond = 20;
constexpr size_t kLogLine = 120;
constexpr int kImageMaxSide = 128;
constexpr int kHookEvery = 1000;

const char *const kStoreReg = "desk.store";
const char *const kLoadedReg = "desk.loaded";
const char *const kImageMeta = "desk.img";
const char *const kBudgetCache = "desk.budget.cache";
constexpr uint32_t kDrawCallsMax = 4096;
constexpr uint32_t kIoBytesMax = 512 * 1024;

}  // namespace

struct Runtime::Internal {
    Runtime *self = nullptr;
    Gfx *gfx = nullptr;
    Platform *plat = nullptr;
    const AppSpec *spec = nullptr;
    // allocator
    size_t used = 0, peak = 0, limit = 0;
    uint32_t oom = 0;
    uint32_t heap_floor = 0;
    // deadline / kill
    int64_t deadline_us = 0;  // 0 = none
    uint32_t deadline_ms = 0;
    const char *cb_name = "";
    bool killed = false;
    char kill_msg[96] = {};
    uint32_t hook_ticks = 0;
    uint32_t draw_calls = 0, io_bytes = 0;
    int entry_status = LUA_OK;
    char entry_error[160] = {};
    bool saved_this_call = false;
    int64_t last_save_us = -1000000;
    // requests from the script
    bool exit_req = false;
    int fps = 30;
    // input
    bool held_a = false, held_b = false;
    // store
    uint32_t store_bytes = 0;
    uint32_t store_limit = 0;
    int store_keys = 0;
    bool store_dirty = false;
    uint32_t store_bad_lines = 0;
    char *linebuf = nullptr;  // kLineBuf bytes, host heap
    FILE *io = nullptr;       // closed by the host after protected calls
    // module loading
    int modules = 0;
    FILE *rf = nullptr;
    char rbuf[256];
    // logging
    int64_t log_window_us = 0;
    int log_count = 0;
    uint32_t log_dropped = 0;
    char warnbuf[kLogLine + 1] = {};
    size_t warnlen = 0;
    int64_t start_us = 0;
};

namespace {

using In = Runtime::Internal;

In *get(lua_State *L) {
    void *ud = nullptr;
    lua_getallocf(L, &ud);
    return static_cast<In *>(ud);
}

// ---------------------------------------------------------------- allocator

void *app_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
    In *in = static_cast<In *>(ud);
    const size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        if (ptr) {
            in->used -= old;
            free(ptr);
        }
        return nullptr;
    }
    if (nsize > old) {
        const size_t grow = nsize - old;
        if (in->used + grow > in->limit) {
            ++in->oom;
            return nullptr;
        }
        const size_t free_heap = in->plat->freeHeap();
        if (free_heap < grow || free_heap - grow < in->heap_floor) {
            ++in->oom;
            return nullptr;
        }
    }
    void *np = realloc(ptr, nsize);
    if (!np) {
        if (nsize <= old) return ptr;  // shrink failed: keep the old block
        ++in->oom;
        return nullptr;
    }
    in->used = in->used - old + nsize;
    if (in->used > in->peak) in->peak = in->used;
    return np;
}

// ---------------------------------------------------------------- deadline

bool mark_expired(In *in, bool precise = true) {
    const bool expired = in->deadline_us && (precise ? in->plat->nowUs() > in->deadline_us
                                                               : in->plat->budgetExpired(in->deadline_us));
    if (!in->killed && expired) {
        in->killed = true;
        snprintf(in->kill_msg, sizeof(in->kill_msg), "killed: %s exceeded its %u ms time budget",
                 in->cb_name, (unsigned)in->deadline_ms);
    }
    return in->killed;
}

void check_budget(lua_State *L, bool precise = false) {
    In *in = get(L);
    if (mark_expired(in, precise)) luaL_error(L, "%s", in->kill_msg);
}

void charge_io(lua_State *L, size_t n) {
    In *in = get(L);
    check_budget(L, true);
    if (n > kIoBytesMax - in->io_bytes) {
        in->killed = true;
        snprintf(in->kill_msg, sizeof(in->kill_msg), "killed: callback IO quota exceeded");
        luaL_error(L, "%s", in->kill_msg);
    }
    in->io_bytes += (uint32_t)n;
}

void count_hook(lua_State *L, lua_Debug *) {
    ++get(L)->hook_ticks;
    check_budget(L, true);
}

int bounded_call(lua_State *L);
int bounded_plain_call(lua_State *L);

void wrap_function(lua_State *L, int index) {
    index = lua_absindex(L, index);
    if (!lua_iscfunction(L, index) || lua_tocfunction(L, index) == bounded_call ||
        lua_tocfunction(L, index) == bounded_plain_call) return;
    lua_getfield(L, LUA_REGISTRYINDEX, kBudgetCache);
    const int cache = lua_gettop(L);
    lua_pushvalue(L, index);
    lua_rawget(L, cache);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        const bool has_upvalues = lua_getupvalue(L, index, 1) != nullptr;
        if (has_upvalues) lua_pop(L, 1);
        lua_pushvalue(L, index);
        lua_pushcclosure(L, has_upvalues ? bounded_call : bounded_plain_call, 1);
        lua_pushvalue(L, index);
        lua_pushvalue(L, -2);
        lua_rawset(L, cache);
    }
    lua_replace(L, index);
    lua_pop(L, 1);
}

// A zero-upvalue C function can run directly on the current argument stack.
// Stateful closures still use lua_call so their original upvalues are visible.
int bounded_plain_call(lua_State *L) {
    check_budget(L);
    const lua_CFunction function = lua_tocfunction(L, lua_upvalueindex(1));
    const int results = function(L);
    check_budget(L);
    const int first = lua_gettop(L) - results + 1;
    for (int i = first; i < first + results; ++i) wrap_function(L, i);
    return results;
}

// Keep the original closure as an upvalue, including gmatch iterator state.
// A weak cache preserves stable function identity without retaining iterators.
int bounded_call(lua_State *L) {
    check_budget(L);
    const int args = lua_gettop(L);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, args, LUA_MULTRET);
    check_budget(L);
    const int results = lua_gettop(L);
    for (int i = 1; i <= results; ++i) wrap_function(L, i);
    return results;
}

void wrap_table(lua_State *L, int index) {
    index = lua_absindex(L, index);
    lua_pushnil(L);
    while (lua_next(L, index)) {
        if (lua_iscfunction(L, -1)) {
            wrap_function(L, -1);
            lua_pushvalue(L, -2);
            lua_pushvalue(L, -2);
            lua_rawset(L, index);
        }
        lua_pop(L, 1);
    }
}

int on_panic(lua_State *L) {
    // Every host entry point is protected, so reaching this is a host bug.
    In *in = get(L);
    const char *msg = lua_tostring(L, -1);
    in->plat->appLog("system", msg ? msg : "lua panic");
    return 0;  // Lua aborts; the boot guard records the crash
}

int msgh(lua_State *L) {
    const char *msg = lua_tostring(L, 1);
    if (!msg) msg = lua_pushfstring(L, "(error object is a %s value)", luaL_typename(L, 1));
    luaL_traceback(L, L, msg, 1);
    return 1;
}

// pcall/xpcall that cannot swallow a kill.
int finish_pcall(lua_State *L, int status, int extra) {
    if (get(L)->killed) return lua_error(L);
    if (status != LUA_OK) {
        lua_pushboolean(L, 0);
        lua_pushvalue(L, -2);
        return 2;
    }
    return lua_gettop(L) - extra;
}

int sb_pcall(lua_State *L) {
    luaL_checkany(L, 1);
    lua_pushboolean(L, 1);
    lua_insert(L, 1);
    const int status = lua_pcall(L, lua_gettop(L) - 2, LUA_MULTRET, 0);
    return finish_pcall(L, status, 0);
}

int sb_xpcall(lua_State *L) {
    const int n = lua_gettop(L);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_pushboolean(L, 1);
    lua_pushvalue(L, 1);
    lua_rotate(L, 3, 2);
    const int status = lua_pcall(L, n - 2, LUA_MULTRET, 2);
    return finish_pcall(L, status, 2);
}

// setmetatable without __gc: Lua runs finalizers with debug hooks disabled
// (lgc.c GCTM sets allowhook = 0), so a looping __gc could never be stopped by
// the deadline hook. An object is only marked for finalization when its
// metatable already has __gc at setmetatable time, so checking here suffices.
int sb_setmetatable(lua_State *L) {
    const int t = lua_type(L, 2);
    luaL_checktype(L, 1, LUA_TTABLE);
    luaL_argexpected(L, t == LUA_TNIL || t == LUA_TTABLE, 2, "nil or table");
    if (t == LUA_TTABLE) {
        lua_pushliteral(L, "__gc");
        const int has_gc = lua_rawget(L, 2) != LUA_TNIL;
        lua_pop(L, 1);
        if (has_gc) return luaL_error(L, "__gc metamethods are not available to apps");
    }
    if (luaL_getmetafield(L, 1, "__metatable") != LUA_TNIL)
        return luaL_error(L, "cannot change a protected metatable");
    lua_settop(L, 2);
    lua_setmetatable(L, 1);
    return 1;
}

int sb_collectgarbage(lua_State *L) {
    const char *opt = luaL_optstring(L, 1, "collect");
    if (strcmp(opt, "count") == 0) {
        const int kb = lua_gc(L, LUA_GCCOUNT, 0);
        const int b = lua_gc(L, LUA_GCCOUNTB, 0);
        lua_pushnumber(L, (lua_Number)kb + (lua_Number)b / 1024);
        return 1;
    }
    if (strcmp(opt, "collect") == 0) {
        lua_gc(L, LUA_GCCOLLECT, 0);
        lua_pushinteger(L, 0);
        return 1;
    }
    if (strcmp(opt, "step") == 0) {
        const lua_Integer step = luaL_optinteger(L, 2, 0);
        if (step < 0 || step > 64) return luaL_argerror(L, 2, "step must be 0..64 KB");
        lua_pushboolean(L, lua_gc(L, LUA_GCSTEP, (int)step));
        return 1;
    }
    if (strcmp(opt, "isrunning") == 0) {
        lua_pushboolean(L, lua_gc(L, LUA_GCISRUNNING, 0));
        return 1;
    }
    return luaL_error(L, "collectgarbage('%s') is not available", opt);
}

// ---------------------------------------------------------------- logging

void emit_log(In *in, const char *line) {
    const int64_t now = in->plat->nowUs();
    if (now - in->log_window_us >= 1000000) {
        in->log_window_us = now;
        in->log_count = 0;
    }
    if (in->log_count >= kLogPerSecond) {
        ++in->log_dropped;
        return;
    }
    ++in->log_count;
    if (in->log_dropped) {
        char note[48];
        snprintf(note, sizeof(note), "(%u log lines dropped)", (unsigned)in->log_dropped);
        in->log_dropped = 0;
        in->plat->appLog(in->spec->id, note);
    }
    in->plat->appLog(in->spec->id, line);
}

int sb_print(lua_State *L) {
    In *in = get(L);
    char line[kLogLine + 1];
    size_t len = 0;
    const int n = lua_gettop(L);
    for (int i = 1; i <= n && len < kLogLine; ++i) {
        size_t sl = 0;
        const char *s = luaL_tolstring(L, i, &sl);
        if (i > 1 && len < kLogLine) line[len++] = ' ';
        for (size_t k = 0; k < sl && len < kLogLine; ++k) {
            const char c = s[k];
            line[len++] = (c >= 32 && c < 127) ? c : '?';
        }
        lua_pop(L, 1);
    }
    line[len] = '\0';
    emit_log(in, line);
    return 0;
}

void warnf(void *ud, const char *msg, int tocont) {
    In *in = static_cast<In *>(ud);
    if (!tocont && in->warnlen == 0 && msg[0] == '@') return;  // control message
    for (const char *p = msg; *p && in->warnlen < kLogLine; ++p) in->warnbuf[in->warnlen++] = *p;
    if (!tocont) {
        in->warnbuf[in->warnlen] = '\0';
        emit_log(in, in->warnbuf);
        in->warnlen = 0;
    }
}

// ---------------------------------------------------------------- gfx

int coord(lua_State *L, int i) {
    const lua_Number n = luaL_checknumber(L, i);
    if (!(n >= -kCoordLimit && n <= kCoordLimit)) luaL_argerror(L, i, "coordinate out of range");
    int v = (int)n;
    if ((lua_Number)v > n) --v;  // floor
    return v;
}

int radius(lua_State *L, int i) {
    const lua_Number n = luaL_checknumber(L, i);
    if (!(n >= 0 && n <= kRadiusLimit)) luaL_argerror(L, i, "radius out of range");
    return (int)n;
}

uint16_t color(lua_State *L, int i) { return (uint16_t)(luaL_checkinteger(L, i) & 0xFFFF); }

Gfx *G(lua_State *L) {
    In *in = get(L);
    if (++in->draw_calls > kDrawCallsMax) {
        in->killed = true;
        snprintf(in->kill_msg, sizeof(in->kill_msg), "killed: frame drawing quota exceeded");
        luaL_error(L, "%s", in->kill_msg);
    }
    return in->gfx;
}

int g_clear(lua_State *L) {
    G(L)->fillScreen(lua_isnoneornil(L, 1) ? 0 : color(L, 1));
    return 0;
}
int g_pixel(lua_State *L) {
    G(L)->pixel(coord(L, 1), coord(L, 2), color(L, 3));
    return 0;
}
int g_hline(lua_State *L) {
    const int w = coord(L, 3);
    if (w > 0) G(L)->hline(coord(L, 1), coord(L, 2), w, color(L, 4));
    return 0;
}
int g_vline(lua_State *L) {
    const int h = coord(L, 3);
    if (h > 0) G(L)->vline(coord(L, 1), coord(L, 2), h, color(L, 4));
    return 0;
}
int g_line(lua_State *L) {
    G(L)->line(coord(L, 1), coord(L, 2), coord(L, 3), coord(L, 4), color(L, 5));
    return 0;
}
int g_rect(lua_State *L) {
    const int w = coord(L, 3), h = coord(L, 4);
    if (w > 0 && h > 0) G(L)->rect(coord(L, 1), coord(L, 2), w, h, color(L, 5));
    return 0;
}
int g_fill_rect(lua_State *L) {
    const int w = coord(L, 3), h = coord(L, 4);
    if (w > 0 && h > 0) G(L)->fillRect(coord(L, 1), coord(L, 2), w, h, color(L, 5));
    return 0;
}
int g_round_rect(lua_State *L) {
    const int w = coord(L, 3), h = coord(L, 4);
    if (w > 0 && h > 0) G(L)->roundRect(coord(L, 1), coord(L, 2), w, h, radius(L, 5), color(L, 6));
    return 0;
}
int g_fill_round_rect(lua_State *L) {
    const int w = coord(L, 3), h = coord(L, 4);
    if (w > 0 && h > 0) G(L)->fillRoundRect(coord(L, 1), coord(L, 2), w, h, radius(L, 5), color(L, 6));
    return 0;
}
int g_circle(lua_State *L) {
    G(L)->circle(coord(L, 1), coord(L, 2), radius(L, 3), color(L, 4));
    return 0;
}
int g_fill_circle(lua_State *L) {
    G(L)->fillCircle(coord(L, 1), coord(L, 2), radius(L, 3), color(L, 4));
    return 0;
}
int g_tri(lua_State *L) {
    G(L)->tri(coord(L, 1), coord(L, 2), coord(L, 3), coord(L, 4), coord(L, 5), coord(L, 6), color(L, 7));
    return 0;
}
int g_fill_tri(lua_State *L) {
    G(L)->fillTri(coord(L, 1), coord(L, 2), coord(L, 3), coord(L, 4), coord(L, 5), coord(L, 6),
                  color(L, 7));
    return 0;
}

int text_size(lua_State *L, int i) {
    const lua_Integer s = luaL_optinteger(L, i, 1);
    return s < 1 ? 1 : (s > 4 ? 4 : (int)s);
}

int g_text(lua_State *L) {
    size_t n = 0;
    const char *s = luaL_checklstring(L, 1, &n);
    const int x = coord(L, 2), y = coord(L, 3);
    const uint16_t c = color(L, 4);
    const int size = text_size(L, 5);
    char buf[kTextMaxChars + 1];
    if (n > (size_t)kTextMaxChars) n = kTextMaxChars;
    for (size_t k = 0; k < n; ++k) buf[k] = (s[k] >= 32 && s[k] < 127) ? s[k] : '?';
    buf[n] = '\0';
    G(L)->text(buf, x, y, c, size);
    lua_pushinteger(L, (lua_Integer)(n * 6 * size));
    return 1;
}

int g_text_width(lua_State *L) {
    size_t n = 0;
    luaL_checklstring(L, 1, &n);
    if (n > (size_t)kTextMaxChars) n = kTextMaxChars;
    lua_pushinteger(L, (lua_Integer)(n * 6 * text_size(L, 2)));
    return 1;
}

int clamp255(lua_State *L, int i) {
    const lua_Number n = luaL_checknumber(L, i);
    if (!isfinite(n)) return luaL_argerror(L, i, "colour must be finite");
    return n <= 0 ? 0 : (n >= 255 ? 255 : (int)n);
}

uint16_t rgb565(int r, int g, int b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

int g_rgb(lua_State *L) {
    lua_pushinteger(L, rgb565(clamp255(L, 1), clamp255(L, 2), clamp255(L, 3)));
    return 1;
}

// Banded vertical gradient between two RGB565 colours.
int g_vgradient(lua_State *L) {
    const int x = coord(L, 1), y = coord(L, 2), w = coord(L, 3), h = coord(L, 4);
    const uint16_t c0 = color(L, 5), c1 = color(L, 6);
    lua_Integer band = luaL_optinteger(L, 7, 4);
    if (band < 1) band = 1;
    if (band > 64) band = 64;
    if (w <= 0 || h <= 0) return 0;
    const int r0 = (c0 >> 11) & 31, g0 = (c0 >> 5) & 63, b0 = c0 & 31;
    const int r1 = (c1 >> 11) & 31, g1 = (c1 >> 5) & 63, b1 = c1 & 31;
    for (int yy = 0; yy < h; yy += (int)band) {
        const int t = h > 1 ? (yy * 256) / (h - 1) : 0;
        const int r = r0 + ((r1 - r0) * t) / 256;
        const int g = g0 + ((g1 - g0) * t) / 256;
        const int b = b0 + ((b1 - b0) * t) / 256;
        const int bh = (yy + band > h) ? h - yy : (int)band;
        G(L)->fillRect(x, y + yy, w, bh, (uint16_t)((r << 11) | (g << 5) | b));
    }
    return 0;
}

struct Image {
    uint16_t w, h;
    uint16_t px[1];
};

bool app_file_path(In *in, const char *rel, char *out, size_t out_size) {
    if (!desk::validRelPath(rel)) return false;
    const int n = snprintf(out, out_size, "%s/%s", in->spec->app_dir, rel);
    return n > 0 && (size_t)n < out_size;
}

// gfx.image(path) -> image. File format "R565": magic, u16 w, u16 h (LE), w*h RGB565 LE.
int g_image(lua_State *L) {
    In *in = get(L);
    const char *rel = luaL_checkstring(L, 1);
    char path[160];
    if (!app_file_path(in, rel, path, sizeof(path))) return luaL_error(L, "invalid image path '%s'", rel);
    unsigned char hdr[8];
    FILE *f = fopen(path, "rb");
    if (!f) return luaL_error(L, "image '%s' not found", rel);
    const size_t got = fread(hdr, 1, sizeof(hdr), f);
    fclose(f);
    charge_io(L, got);
    if (got != sizeof(hdr) || memcmp(hdr, "R565", 4) != 0) return luaL_error(L, "'%s' is not an R565 image", rel);
    const int w = hdr[4] | (hdr[5] << 8), h = hdr[6] | (hdr[7] << 8);
    if (w < 1 || h < 1 || w > kImageMaxSide || h > kImageMaxSide) return luaL_error(L, "image '%s' too large", rel);
    const size_t bytes = (size_t)w * (size_t)h * 2;
    Image *img = static_cast<Image *>(lua_newuserdatauv(L, sizeof(Image) - sizeof(uint16_t) + bytes, 0));
    img->w = (uint16_t)w;
    img->h = (uint16_t)h;
    in->rf = fopen(path, "rb");
    size_t rd = 0;
    if (in->rf) {
        if (fseek(in->rf, 8, SEEK_SET) == 0) {
            while (rd < bytes) {
                const size_t chunk = bytes - rd > 256 ? 256 : bytes - rd;
                charge_io(L, chunk);
                const size_t n = fread((uint8_t *)img->px + rd, 1, chunk, in->rf);
                rd += n;
                if (n != chunk) break;
            }
        }
        fclose(in->rf);
        in->rf = nullptr;
    }
    if (rd != bytes) return luaL_error(L, "image '%s' truncated", rel);
    luaL_setmetatable(L, kImageMeta);
    return 1;
}

int g_draw(lua_State *L) {
    Image *img = static_cast<Image *>(luaL_checkudata(L, 1, kImageMeta));
    const int x = coord(L, 2), y = coord(L, 3);
    const bool use_key = !lua_isnoneornil(L, 4);
    G(L)->bitmap(x, y, img->px, img->w, img->h, use_key, use_key ? color(L, 4) : 0);
    return 0;
}

int g_image_size(lua_State *L) {
    Image *img = static_cast<Image *>(luaL_checkudata(L, 1, kImageMeta));
    lua_pushinteger(L, img->w);
    lua_pushinteger(L, img->h);
    return 2;
}

const luaL_Reg kGfx[] = {
    {"clear", g_clear},
    {"pixel", g_pixel},
    {"hline", g_hline},
    {"vline", g_vline},
    {"line", g_line},
    {"rect", g_rect},
    {"fill_rect", g_fill_rect},
    {"round_rect", g_round_rect},
    {"fill_round_rect", g_fill_round_rect},
    {"circle", g_circle},
    {"fill_circle", g_fill_circle},
    {"tri", g_tri},
    {"fill_tri", g_fill_tri},
    {"text", g_text},
    {"text_width", g_text_width},
    {"rgb", g_rgb},
    {"vgradient", g_vgradient},
    {"image", g_image},
    {"draw", g_draw},
    {"image_size", g_image_size},
    {nullptr, nullptr},
};

// ---------------------------------------------------------------- input / led

int key_arg(lua_State *L, int i) {
    const char *k = luaL_checkstring(L, i);
    if (strcmp(k, "a") == 0) return 'a';
    if (strcmp(k, "b") == 0) return 'b';
    return luaL_argerror(L, i, "key must be \"a\" or \"b\"");
}

int i_held(lua_State *L) {
    In *in = get(L);
    lua_pushboolean(L, key_arg(L, 1) == 'a' ? in->held_a : in->held_b);
    return 1;
}

const luaL_Reg kInput[] = {{"held", i_held}, {nullptr, nullptr}};

int l_set(lua_State *L) {
    const lua_Integer slot = luaL_checkinteger(L, 1);
    if (slot < 0 || slot > 7) return luaL_argerror(L, 1, "slot must be 0..7");
    get(L)->plat->ledSet((int)slot, (uint8_t)clamp255(L, 2), (uint8_t)clamp255(L, 3), (uint8_t)clamp255(L, 4));
    return 0;
}
int l_fill(lua_State *L) {
    const uint8_t r = (uint8_t)clamp255(L, 1), g = (uint8_t)clamp255(L, 2), b = (uint8_t)clamp255(L, 3);
    for (int i = 0; i < 8; ++i) get(L)->plat->ledSet(i, r, g, b);
    return 0;
}
int l_clear(lua_State *L) {
    get(L)->plat->ledClear();
    return 0;
}

desk::Rgb ledColor(lua_State *L, int first) {
    return {(uint8_t)clamp255(L,first), (uint8_t)clamp255(L,first+1), (uint8_t)clamp255(L,first+2)};
}
int ledBound(lua_State *L, int arg, int fallback, int lo, int hi) {
    if (lua_isnoneornil(L,arg)) return fallback;
    const lua_Number value = luaL_checknumber(L,arg);
    if (!isfinite(value)) return luaL_argerror(L,arg,"must be finite");
    return value <= lo ? lo : value >= hi ? hi : (int)value;
}
int l_progress(lua_State *L) {
    const lua_Number frac = luaL_checknumber(L,1);
    if (!isfinite(frac)) return luaL_argerror(L,1,"fraction must be finite");
    const uint16_t q = frac <= 0 ? 0 : frac >= 1 ? 32768 : (uint16_t)(frac*32768);
    get(L)->plat->ledFx({desk::Fx::Progress,ledColor(L,2),255,0,q,0,0,0}); return 0;
}
int l_busy(lua_State *L) {
    get(L)->plat->ledFx({desk::Fx::Busy,ledColor(L,1),255,0,0,1000,0,0}); return 0;
}
int l_breathe(lua_State *L) {
    const auto color = ledColor(L,1);
    const uint16_t period = ledBound(L,4,2000,600,10000);
    get(L)->plat->ledFx({desk::Fx::Breathe,color,255,0,0,period,0,0}); return 0;
}
int l_flash(lua_State *L) {
    const auto color = ledColor(L,1);
    const uint8_t count = ledBound(L,4,1,1,3);
    get(L)->plat->ledFlash({desk::Fx::Flash,color,255,0,0,0,count,0}); return 0;
}
int l_led_stop(lua_State *L) {
    get(L)->plat->ledFx({desk::Fx::Raw,{},255,0,0,0,0,0}); return 0;
}
const luaL_Reg kLed[] = {{"set",l_set},{"fill",l_fill},{"clear",l_clear},
    {"progress",l_progress},{"busy",l_busy},{"breathe",l_breathe},{"flash",l_flash},{"stop",l_led_stop},{nullptr,nullptr}};

// ---------------------------------------------------------------- sys

int s_millis(lua_State *L) {
    In *in = get(L);
    lua_pushinteger(L, (lua_Integer)((in->plat->nowUs() - in->start_us) / 1000));
    return 1;
}

int s_time(lua_State *L) {
    int y, mo, d, h, mi, s, wd;
    if (!get(L)->plat->wallTime(&y, &mo, &d, &h, &mi, &s, &wd)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 7);
    lua_pushinteger(L, y), lua_setfield(L, -2, "year");
    lua_pushinteger(L, mo), lua_setfield(L, -2, "month");
    lua_pushinteger(L, d), lua_setfield(L, -2, "day");
    lua_pushinteger(L, h), lua_setfield(L, -2, "hour");
    lua_pushinteger(L, mi), lua_setfield(L, -2, "min");
    lua_pushinteger(L, s), lua_setfield(L, -2, "sec");
    lua_pushinteger(L, wd), lua_setfield(L, -2, "wday");
    return 1;
}

int s_random(lua_State *L) {
    const lua_Integer lo = luaL_checkinteger(L, 1), hi = luaL_checkinteger(L, 2);
    if (hi < lo) return luaL_argerror(L, 2, "empty interval");
    const uint32_t span = (uint32_t)hi - (uint32_t)lo + 1u;
    const uint32_t r = get(L)->plat->random32();
    const int64_t value = (int64_t)lo + (int64_t)(span == 0 ? r : r % span);
    lua_pushinteger(L, (lua_Integer)value);
    return 1;
}

int s_exit(lua_State *L) {
    get(L)->exit_req = true;
    return 0;
}

int s_set_fps(lua_State *L) {
    lua_Integer f = luaL_checkinteger(L, 1);
    get(L)->fps = f < 5 ? 5 : (f > 30 ? 30 : (int)f);
    return 0;
}

int s_mem(lua_State *L) {
    In *in = get(L);
    lua_pushinteger(L, (lua_Integer)in->used);
    lua_pushinteger(L, (lua_Integer)in->limit);
    return 2;
}

const luaL_Reg kSys[] = {
    {"millis", s_millis}, {"time", s_time}, {"random", s_random}, {"log", sb_print},
    {"exit", s_exit},     {"set_fps", s_set_fps}, {"mem", s_mem},  {nullptr, nullptr},
};

// ---------------------------------------------------------------- store

size_t esc_len(const char *s, size_t n) {
    size_t k = 0;
    for (size_t i = 0; i < n; ++i) k += (s[i] == '\0' || s[i] == '\\' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t') ? 2 : 1;
    return k;
}

size_t value_len(lua_State *L, int idx) {
    char tmp[32];
    switch (lua_type(L, idx)) {
        case LUA_TBOOLEAN:
            return 1;
        case LUA_TNUMBER:
            if (lua_isinteger(L, idx)) return (size_t)snprintf(tmp, sizeof(tmp), "%ld", (long)lua_tointeger(L, idx));
            return (size_t)snprintf(tmp, sizeof(tmp), "%.9g", (double)lua_tonumber(L, idx));
        case LUA_TSTRING: {
            size_t n = 0;
            const char *s = lua_tolstring(L, idx, &n);
            return esc_len(s, n);
        }
        default:
            return 0;
    }
}

size_t entry_len(size_t key_len, lua_State *L, int idx) { return key_len + 3 + value_len(L, idx); }

void push_store(lua_State *L) { lua_getfield(L, LUA_REGISTRYINDEX, kStoreReg); }

int st_get(lua_State *L) {
    const bool has_default = lua_gettop(L) >= 2;
    size_t kn = 0;
    const char *k = luaL_checklstring(L, 1, &kn);
    if (!desk::validStoreKey(k, kn)) return luaL_argerror(L, 1, "invalid store key");
    push_store(L);
    lua_getfield(L, -1, k);
    if (lua_isnil(L, -1) && has_default) lua_pushvalue(L, 2);
    return 1;
}

int st_set(lua_State *L) {
    In *in = get(L);
    size_t kn = 0;
    const char *k = luaL_checklstring(L, 1, &kn);
    if (!desk::validStoreKey(k, kn)) return luaL_argerror(L, 1, "key must match [A-Za-z0-9_.-]{1,32}");
    const int t = lua_type(L, 2);
    if (t != LUA_TNIL && t != LUA_TBOOLEAN && t != LUA_TNUMBER && t != LUA_TSTRING)
        return luaL_argerror(L, 2, "value must be nil, boolean, number or string");
    if (t == LUA_TSTRING && lua_rawlen(L, 2) > kStoreValueMax)
        return luaL_argerror(L, 2, "string value longer than 1024 bytes");
    lua_settop(L, 2);
    push_store(L);                 // 3
    lua_getfield(L, 3, k);         // 4 old
    const bool had = !lua_isnil(L, 4);
    const size_t old_len = had ? entry_len(kn, L, 4) : 0;
    const size_t new_len = (t == LUA_TNIL) ? 0 : entry_len(kn, L, 2);
    if (!had && t != LUA_TNIL && in->store_keys >= kStoreKeysMax) return luaL_error(L, "store: too many keys (max %d)", kStoreKeysMax);
    const size_t next = in->store_bytes - old_len + new_len;
    if (new_len > old_len && next > in->store_limit)
        return luaL_error(L, "store quota exceeded (%d of %d bytes)", (int)next, (int)in->store_limit);
    lua_pushvalue(L, 2);
    lua_setfield(L, 3, k);
    in->store_bytes = (uint32_t)next;
    if (had && t == LUA_TNIL) --in->store_keys;
    if (!had && t != LUA_TNIL) ++in->store_keys;
    in->store_dirty = true;
    return 0;
}

int st_keys(lua_State *L) {
    push_store(L);
    lua_newtable(L);
    int i = 0;
    lua_pushnil(L);
    while (lua_next(L, -3) != 0) {
        lua_pop(L, 1);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, ++i);
    }
    return 1;
}

void store_path(In *in, char *out, size_t n, const char *suffix) {
    snprintf(out, n, "%s/store.kv%s", in->spec->data_dir, suffix);
}

// Writes a bounded private-store snapshot through a temporary file.
// Called only under a protected boundary; deadline checks can raise.
bool store_write(lua_State *L, In *in) {
    check_budget(L);
    char tmp[160], path[160];
    store_path(in, tmp, sizeof(tmp), ".tmp");
    store_path(in, path, sizeof(path), "");
    mkdir(in->spec->data_dir, 0775);
    in->io = fopen(tmp, "wb");
    if (!in->io) return false;
    FILE *f = in->io;
    fputs("DSKV1\n", f);
    push_store(L);
    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        const char *key = lua_tostring(L, -2);  // keys are validated strings
        charge_io(L, entry_len(strlen(key), L, -1));
        switch (lua_type(L, -1)) {
            case LUA_TBOOLEAN:
                fprintf(f, "b%s=%d\n", key, lua_toboolean(L, -1) ? 1 : 0);
                break;
            case LUA_TNUMBER:
                if (lua_isinteger(L, -1)) fprintf(f, "i%s=%ld\n", key, (long)lua_tointeger(L, -1));
                else fprintf(f, "n%s=%.9g\n", key, (double)lua_tonumber(L, -1));
                break;
            case LUA_TSTRING: {
                size_t n = 0;
                const char *s = lua_tolstring(L, -1, &n);
                fprintf(f, "s%s=", key);
                for (size_t i = 0; i < n; ++i) {
                    if (!(i % 64)) check_budget(L);
                    switch (s[i]) {
                        case '\0': fputs("\\0", f); break;
                        case '\\': fputs("\\\\", f); break;
                        case '\n': fputs("\\n", f); break;
                        case '\r': fputs("\\r", f); break;
                        case '\t': fputs("\\t", f); break;
                        default: fputc(s[i], f);
                    }
                }
                fputc('\n', f);
                break;
            }
            default:
                break;
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    const bool ok = fflush(f) == 0 && !ferror(f);
    fclose(f);
    in->io = nullptr;
    check_budget(L);
    if (!ok) {
        remove(tmp);
        return false;
    }
    if (rename(tmp, path) != 0) {
        remove(tmp);
        return false;
    }
    in->store_dirty = false;
    return true;
}

int st_save(lua_State *L) {
    In *in = get(L);
    if (!in->store_dirty) { lua_pushboolean(L, 1); return 1; }
    const int64_t now = in->plat->nowUs();
    if (in->saved_this_call || now - in->last_save_us < 1000000) {
        lua_pushboolean(L, 0);
        return 1;
    }
    in->saved_this_call = true;
    in->last_save_us = now;
    lua_pushboolean(L, store_write(L, in));
    return 1;
}

const luaL_Reg kStore[] = {
    {"get", st_get}, {"set", st_set}, {"keys", st_keys}, {"save", st_save}, {nullptr, nullptr},
};

// Protected: loads data_dir/store.kv into the registry table.
int store_load_c(lua_State *L) {
    In *in = get(L);
    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kStoreReg);
    char path[160];
    store_path(in, path, sizeof(path), "");
    in->io = fopen(path, "rb");
    if (!in->io) return 0;
    struct stat info;
    if (fstat(fileno(in->io), &info) == 0 && info.st_size > (long)(kStoreMax + 64))
        return luaL_error(L, "store file exceeds maximum size");
    push_store(L);
    const int t = lua_gettop(L);
    char *line = in->linebuf;
    bool first = true;
    for (;;) {
        charge_io(L, kLineBuf);
        if (!fgets(line, (int)kLineBuf, in->io)) break;
        size_t n = strlen(line);
        if (n == kLineBuf - 1 && line[n - 1] != '\n') {
            int c;
            do { charge_io(L, 1); c = fgetc(in->io); } while (c != '\n' && c != EOF);
            ++in->store_bad_lines;
            continue;
        }
        if (n && line[n - 1] == '\n') line[--n] = '\0';
        if (first) {
            first = false;
            if (strcmp(line, "DSKV1") != 0) {
                ++in->store_bad_lines;
                break;
            }
            continue;
        }
        char *eq = strchr(line, '=');
        if (n < 3 || !eq) {
            ++in->store_bad_lines;
            continue;
        }
        const char type = line[0];
        const char *key = line + 1;
        const size_t kn = (size_t)(eq - key);
        *eq = '\0';
        char *val = eq + 1;
        if (!desk::validStoreKey(key, kn)) {
            ++in->store_bad_lines;
            continue;
        }
        if (type == 's') {
            char *w = val;
            for (char *r = val; *r; ++r) {
                if (*r == '\\' && r[1]) {
                    ++r;
                    *w++ = (*r == 'n') ? '\n' : (*r == 'r') ? '\r' : (*r == 't') ? '\t' : (*r == '0') ? '\0' : *r;
                } else {
                    *w++ = *r;
                }
            }
            if ((size_t)(w - val) > kStoreValueMax) return luaL_error(L, "saved string exceeds quota");
            lua_pushlstring(L, val, (size_t)(w - val));
        } else if (type == 'i') {
            lua_pushinteger(L, (lua_Integer)strtol(val, nullptr, 10));
        } else if (type == 'n') {
            lua_pushnumber(L, (lua_Number)strtod(val, nullptr));
        } else if (type == 'b') {
            lua_pushboolean(L, val[0] == '1');
        } else {
            ++in->store_bad_lines;
            continue;
        }
        const size_t added = entry_len(kn, L, -1);
        lua_getfield(L, t, key);
        const bool existed = !lua_isnil(L, -1);
        const size_t previous = existed ? entry_len(kn, L, -1) : 0;
        lua_pop(L, 1);
        const size_t next = in->store_bytes - previous + added;
        if (next > in->store_limit || (!existed && in->store_keys >= kStoreKeysMax))
            return luaL_error(L, "saved data exceeds app storage quota");
        in->store_bytes = (uint32_t)next;
        if (!existed) ++in->store_keys;
        lua_setfield(L, t, key);
    }
    // recompute accounting from what was actually loaded
    in->store_bytes = 0;
    in->store_keys = 0;
    lua_pushnil(L);
    while (lua_next(L, t) != 0) {
        size_t kn = 0;
        lua_tolstring(L, -2, &kn);
        in->store_bytes += (uint32_t)entry_len(kn, L, -1);
        ++in->store_keys;
        lua_pop(L, 1);
    }
    return 0;
}

int store_save_c(lua_State *L) {
    In *in = get(L);
    if (in->store_dirty && !store_write(L, in)) in->plat->appLog(in->spec->id, "store: save failed");
    return 0;
}

// ---------------------------------------------------------------- require

const char *reader(lua_State *L, void *ud, size_t *size) {
    In *in = static_cast<In *>(ud);
    charge_io(L, sizeof(in->rbuf));
    *size = fread(in->rbuf, 1, sizeof(in->rbuf), in->rf);
    return *size ? in->rbuf : nullptr;
}

// Loads a text chunk from app_dir/rel. Pushes the function or an error string.
int load_app_file(lua_State *L, In *in, const char *rel) {
    char path[160];
    if (!app_file_path(in, rel, path, sizeof(path))) {
        lua_pushfstring(L, "invalid path '%s'", rel);
        return LUA_ERRFILE;
    }
    struct stat st;
    if (stat(path, &st) != 0) {
        lua_pushfstring(L, "file '%s' not found", rel);
        return LUA_ERRFILE;
    }
    if ((size_t)st.st_size > kScriptMax) {
        lua_pushfstring(L, "file '%s' larger than %d bytes", rel, (int)kScriptMax);
        return LUA_ERRFILE;
    }
    in->rf = fopen(path, "rb");
    if (!in->rf) {
        lua_pushfstring(L, "cannot open '%s'", rel);
        return LUA_ERRFILE;
    }
    char chunkname[72];
    snprintf(chunkname, sizeof(chunkname), "@%s", rel);
    const int status = lua_load(L, reader, in, chunkname, "t");
    fclose(in->rf);
    in->rf = nullptr;
    return status;
}

int entry_c(lua_State *L) {
    In *in = get(L);
    in->entry_status = load_app_file(L, in, in->spec->entry);
    if (in->entry_status != LUA_OK) {
        snprintf(in->entry_error, sizeof(in->entry_error), "%s",
                 lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "load failed");
        return lua_error(L);
    }
    lua_call(L, 0, 0);
    check_budget(L);
    return 0;
}

int sb_require(lua_State *L) {
    In *in = get(L);
    const char *name = luaL_checkstring(L, 1);
    lua_settop(L, 1);
    lua_getfield(L, LUA_REGISTRYINDEX, kLoadedReg);  // 2
    lua_getfield(L, 2, name);
    if (!lua_isnil(L, -1)) return 1;
    lua_pop(L, 1);
    if (in->modules >= kModulesMax) return luaL_error(L, "require: too many modules (max %d)", kModulesMax);
    char rel[80];
    size_t n = strlen(name);
    if (n == 0 || n > 60) return luaL_error(L, "require: invalid module name");
    for (size_t i = 0; i < n; ++i) rel[i] = name[i] == '.' ? '/' : name[i];
    memcpy(rel + n, ".lua", 5);
    const int status = load_app_file(L, in, rel);
    if (status != LUA_OK) return luaL_error(L, "require '%s': %s", name, lua_tostring(L, -1));
    ++in->modules;
    lua_pushstring(L, name);
    lua_call(L, 1, 1);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, 2, name);
    return 1;
}

// ---------------------------------------------------------------- environment

int fast_sin(lua_State *L) { lua_pushnumber(L, desk_sinf((float)luaL_checknumber(L, 1))); return 1; }
int fast_cos(lua_State *L) { lua_pushnumber(L, desk_cosf((float)luaL_checknumber(L, 1))); return 1; }

int setup_env_c(lua_State *L) {
    In *in = get(L);
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_settop(L, 0);

    static const char *const kRemove[] = {"dofile", "loadfile", "load", "loadstring", nullptr};
    for (int i = 0; kRemove[i]; ++i) {
        lua_pushnil(L);
        lua_setglobal(L, kRemove[i]);
    }
    lua_getglobal(L, LUA_STRLIBNAME);
    lua_pushnil(L);
    lua_setfield(L, -2, "dump");
    lua_pop(L, 1);

    lua_register(L, "pcall", sb_pcall);
    lua_register(L, "xpcall", sb_xpcall);
    lua_register(L, "collectgarbage", sb_collectgarbage);
    lua_register(L, "setmetatable", sb_setmetatable);
    lua_register(L, "print", sb_print);
    lua_register(L, "require", sb_require);

    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, kLoadedReg);
    luaL_newmetatable(L, kImageMeta);
    // Never expose host userdata metatables: finalizers run without hooks.
    lua_pushliteral(L, "protected image");
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);

    luaL_newlib(L, kGfx);
    lua_pushinteger(L, in->gfx->width());
    lua_setfield(L, -2, "W");
    lua_pushinteger(L, in->gfx->height());
    lua_setfield(L, -2, "H");
    lua_setglobal(L, "gfx");

    luaL_newlib(L, kInput);
    lua_setglobal(L, "input");

    if (in->spec->caps & CAP_LED) {
        luaL_newlib(L, kLed);
        lua_setglobal(L, "led");
    }

    luaL_newlib(L, kSys);
    lua_pushinteger(L, kApiVersion);
    lua_setfield(L, -2, "api");
    lua_pushstring(L, in->spec->id);
    lua_setfield(L, -2, "app_id");
    lua_pushstring(L, in->spec->version);
    lua_setfield(L, -2, "app_version");
    lua_setglobal(L, "sys");

    luaL_newlib(L, kStore);
    lua_setglobal(L, "store");

    // Seed math.random from the hardware RNG.
    lua_getglobal(L, LUA_MATHLIBNAME);
    lua_pushcfunction(L, fast_sin);
    lua_setfield(L, -2, "sin");
    lua_pushcfunction(L, fast_cos);
    lua_setfield(L, -2, "cos");
    lua_getfield(L, -1, "randomseed");
    lua_pushinteger(L, (lua_Integer)(in->plat->random32() & 0x7FFFFFFF));
    lua_call(L, 1, 0);
    lua_pop(L, 1);

    lua_newtable(L);
    lua_newtable(L);
    lua_pushliteral(L, "kv");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, kBudgetCache);
    static const char *const libraries[] = {"math", "string", "table", "utf8", "gfx", "input", "led", "sys", "store"};
    for (const char *name : libraries) {
        lua_getglobal(L, name);
        if (lua_istable(L, -1)) wrap_table(L, -1);
        lua_pop(L, 1);
    }
    lua_pushglobaltable(L);
    wrap_table(L, -1);
    lua_pop(L, 1);
    // Lua also exposes C arithmetic functions through the string metatable.
    lua_pushliteral(L, "");
    if (lua_getmetatable(L, -1)) {
        wrap_table(L, -1);
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return 0;
}

// Protected trampoline: [name lightuserdata, args...] -> calls global `name`.
// Static-string args arrive as light userdata and become Lua strings here,
// where allocation failures are caught.
int dispatch_c(lua_State *L) {
    const char *name = static_cast<const char *>(lua_touserdata(L, 1));
    const int top = lua_gettop(L);
    for (int i = 2; i <= top; ++i) {
        if (lua_islightuserdata(L, i)) {
            lua_pushstring(L, static_cast<const char *>(lua_touserdata(L, i)));
            lua_replace(L, i);
        }
    }
    lua_getglobal(L, name);
    if (!lua_isfunction(L, -1)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_replace(L, 1);
    lua_call(L, top - 1, 0);
    lua_pushboolean(L, 1);
    return 1;
}

}  // namespace

const char *failName(Fail f) {
    switch (f) {
        case Fail::None: return "none";
        case Fail::Api: return "api";
        case Fail::Load: return "load";
        case Fail::Syntax: return "syntax";
        case Fail::Runtime: return "runtime";
        case Fail::Timeout: return "timeout";
        case Fail::Memory: return "memory";
    }
    return "?";
}

Runtime::Runtime(Gfx *gfx, Platform *plat) : gfx_(gfx), plat_(plat) {}

Runtime::~Runtime() { closeVm(); }

void Runtime::failWith(Fail f, const char *msg) {
    fail_ = f;
    snprintf(error_, sizeof(error_), "%s", msg ? msg : "unknown error");
    state_ = State::Failed;
    char line[sizeof(error_) + 32];
    snprintf(line, sizeof(line), "FAILED (%s): %s", failName(f), error_);
    plat_->appLog(spec_.id, line);
    // Keep values the app already stored (e.g. a high score set before the
    // error). The save runs C code only, so it works even after a kill.
    if (L_ && in_ && in_->store_dirty) {
        in_->cb_name = "store save";
        in_->killed = false;  // system-only recovery write, independently budgeted
        protectedCall(store_save_c, budget.exit_us, nullptr);
    }
    closeVm();
}

void Runtime::failFromStatus(int status, const char *what) {
    const char *msg = (L_ && lua_type(L_, -1) == LUA_TSTRING) ? lua_tostring(L_, -1) : what;
    Fail f = Fail::Runtime;
    if (in_ && in_->killed) { f = Fail::Timeout; msg = in_->kill_msg; }
    else if (status == LUA_ERRMEM) f = Fail::Memory;
    else if (status == LUA_ERRSYNTAX) f = Fail::Syntax;
    // copy before closing the VM (msg points into it)
    char buf[sizeof(error_)];
    snprintf(buf, sizeof(buf), "%s", msg ? msg : what);
    failWith(f, buf);
}

void Runtime::closeVm() {
    if (L_) {
        // Finalizers may run during close: keep them under a deadline.
        in_->deadline_ms = budget.exit_us / 1000;
        in_->deadline_us = plat_->nowUs() + budget.exit_us;
        plat_->armBudget(in_->deadline_us);
        in_->cb_name = "close";
        lua_close(L_);
        L_ = nullptr;
    }
    if (in_) {
        if (in_->io) fclose(in_->io);
        if (in_->rf) fclose(in_->rf);
        char tmp[160];
        store_path(in_, tmp, sizeof(tmp), ".tmp");
        remove(tmp);  // failed writes never leave a second private-store copy
        stats_.mem_used = (uint32_t)in_->used;  // should be 0 after close
        free(in_->linebuf);
        delete in_;
        in_ = nullptr;
    }
}

bool Runtime::protectedCall(int (*fn)(lua_State *), uint32_t limit_us, int *status_out) {
    lua_settop(L_, 0);
    in_->io_bytes = 0;
    in_->saved_this_call = false;
    in_->deadline_ms = limit_us / 1000;
    in_->deadline_us = plat_->nowUs() + limit_us;
    plat_->armBudget(in_->deadline_us);
    lua_pushcfunction(L_, msgh);
    lua_pushcfunction(L_, fn);
    // Parser depth failures occur at the C-call limit. Invoking a message
    // handler there would itself overflow and erase the useful parser error.
    int status = lua_pcall(L_, 0, 0, fn == entry_c ? 0 : 1);
    if (in_->io) {
        fclose(in_->io);
        in_->io = nullptr;
    }
    if (in_->rf) { fclose(in_->rf); in_->rf = nullptr; }
    if (status == LUA_OK && mark_expired(in_)) status = LUA_ERRRUN;
    in_->deadline_us = 0;
    if (status_out) *status_out = status;
    return status == LUA_OK;
}

bool Runtime::call(const char *name, int n, const intptr_t *iargs, const char *const *sargs, uint32_t limit_us) {
    if (!L_) return false;
    lua_settop(L_, 0);
    in_->cb_name = name;
    in_->io_bytes = 0;
    in_->saved_this_call = false;
    in_->deadline_ms = limit_us / 1000;
    in_->deadline_us = plat_->nowUs() + limit_us;
    plat_->armBudget(in_->deadline_us);
    lua_pushcfunction(L_, msgh);
    lua_pushcfunction(L_, dispatch_c);
    lua_pushlightuserdata(L_, const_cast<char *>(name));
    for (int i = 0; i < n; ++i) {
        if (sargs && sargs[i]) lua_pushlightuserdata(L_, const_cast<char *>(sargs[i]));
        else lua_pushinteger(L_, (lua_Integer)iargs[i]);
    }
    int status = lua_pcall(L_, n + 1, 1, 1);
    if (in_->io) { fclose(in_->io); in_->io = nullptr; }
    if (in_->rf) { fclose(in_->rf); in_->rf = nullptr; }
    if (status == LUA_OK && mark_expired(in_)) status = LUA_ERRRUN;
    in_->deadline_us = 0;
    stats_.hook_ticks = in_->hook_ticks;
    stats_.mem_used = (uint32_t)in_->used;
    stats_.mem_peak = (uint32_t)in_->peak;
    stats_.oom_events = in_->oom;
    stats_.store_bytes = in_->store_bytes;
    fps_ = in_->fps;
    exit_requested_ = exit_requested_ || in_->exit_req;
    if (status != LUA_OK) {
        char what[64];
        snprintf(what, sizeof(what), "error in %s()", name);
        failFromStatus(status, what);
        return false;
    }
    lua_settop(L_, 0);
    return true;
}

bool Runtime::start(const AppSpec &spec) {
    closeVm();
    spec_ = spec;
    state_ = State::Idle;
    fail_ = Fail::None;
    error_[0] = '\0';
    exit_requested_ = false;
    fps_ = 30;
    stats_ = Stats{};

    if (spec_.api > kApiVersion) {
        char msg[96];
        snprintf(msg, sizeof(msg), "app needs API %d, this device has API %d", spec_.api, kApiVersion);
        state_ = State::Failed;
        fail_ = Fail::Api;
        snprintf(error_, sizeof(error_), "%s", msg);
        plat_->appLog(spec_.id, msg);
        return false;
    }
    if (spec_.mem_limit < kMemMin) spec_.mem_limit = kMemMin;
    if (spec_.mem_limit > kMemMax) spec_.mem_limit = kMemMax;
    if (spec_.storage_limit > kStoreMax) spec_.storage_limit = kStoreMax;

    in_ = new Internal();
    in_->self = this;
    in_->gfx = gfx_;
    in_->plat = plat_;
    in_->spec = &spec_;
    in_->limit = spec_.mem_limit;
    in_->heap_floor = budget.heap_floor;
    in_->store_limit = spec_.storage_limit;
    in_->linebuf = static_cast<char *>(malloc(kLineBuf));
    in_->start_us = plat_->nowUs();
    in_->log_window_us = in_->start_us;
    stats_.mem_limit = spec_.mem_limit;
    if (!in_->linebuf) {
        failWith(Fail::Memory, "host buffer allocation failed");
        return false;
    }

    L_ = lua_newstate(app_alloc, in_);
    if (!L_) {
        failWith(Fail::Memory, "cannot create Lua state (memory)");
        return false;
    }
    lua_atpanic(L_, on_panic);
    lua_setwarnf(L_, warnf, in_);
    lua_sethook(L_, count_hook, LUA_MASKCOUNT, kHookEvery);

    const int64_t t0 = plat_->nowUs();
    int status = LUA_OK;
    in_->cb_name = "setup";
    if (!protectedCall(setup_env_c, budget.init_us, &status)) {
        failFromStatus(status, "environment setup failed");
        return false;
    }
    in_->cb_name = "store load";
    if (!protectedCall(store_load_c, budget.init_us, &status)) {
        failFromStatus(status, "store load failed");
        return false;
    }

    // Parse, load and execute under one protected boundary and shared deadline.
    const int64_t init_deadline = t0 + budget.init_us;
    const int64_t chunk_budget = init_deadline - plat_->nowUs();
    if (chunk_budget <= 0) {
        failWith(Fail::Timeout, "initialization exceeded its shared time budget");
        return false;
    }
    in_->cb_name = "main chunk";
    if (!protectedCall(entry_c, (uint32_t)chunk_budget, &status)) {
        if (in_->entry_status != LUA_OK && !in_->killed) {
            const int st = in_->entry_status;
            char buf[sizeof(error_)];
            snprintf(buf, sizeof(buf), "%s", in_->entry_error);
            failWith(st == LUA_ERRFILE ? Fail::Load : st == LUA_ERRMEM ? Fail::Memory : Fail::Syntax, buf);
        } else failFromStatus(status, "error in main chunk");
        return false;
    }
    const int64_t remaining = init_deadline - plat_->nowUs();
    if (remaining <= 0) {
        failWith(Fail::Timeout, "initialization exceeded its shared time budget");
        return false;
    }
    if (!call("init", 0, nullptr, nullptr, (uint32_t)remaining)) return false;
    stats_.init_us = (uint32_t)(plat_->nowUs() - t0);
    state_ = State::Running;
    return true;
}

void Runtime::frame(uint32_t dt_ms) {
    if (state_ != State::Running) return;
    in_->draw_calls = 0;  // shared by update, draw and subsequent key callbacks
    if (dt_ms > 250) dt_ms = 250;
    const intptr_t dt = (intptr_t)dt_ms;
    int64_t t0 = plat_->nowUs();
    if (!call("update", 1, &dt, nullptr, budget.callback_us)) return;
    int64_t t1 = plat_->nowUs();
    if (!call("draw", 0, nullptr, nullptr, budget.callback_us)) return;
    int64_t t2 = plat_->nowUs();
    stats_.update_us_last = (uint32_t)(t1 - t0);
    stats_.draw_us_last = (uint32_t)(t2 - t1);
    if (stats_.update_us_last > stats_.update_us_max) stats_.update_us_max = stats_.update_us_last;
    if (stats_.draw_us_last > stats_.draw_us_max) stats_.draw_us_max = stats_.draw_us_last;
    stats_.update_us_sum += stats_.update_us_last;
    stats_.draw_us_sum += stats_.draw_us_last;
    ++stats_.frames;
}

void Runtime::key(char key, const char *kind) {
    if (state_ != State::Running) return;
    if (key == 'a' && in_) {
        if (strcmp(kind, "down") == 0) in_->held_a = true;
        if (strcmp(kind, "up") == 0) in_->held_a = false;
    }
    const char *sargs[2] = {key == 'a' ? "a" : "b", kind};
    const intptr_t iargs[2] = {0, 0};
    call("on_key", 2, iargs, sargs, budget.callback_us);
}

void Runtime::setHeld(bool a, bool b) {
    if (!in_) return;
    in_->held_a = a;
    in_->held_b = b;
}

void Runtime::pause() {
    if (state_ != State::Running) return;
    if (call("on_pause", 0, nullptr, nullptr, budget.callback_us)) state_ = State::Paused;
}

void Runtime::resume() {
    if (state_ != State::Paused) return;
    state_ = State::Running;
    call("on_resume", 0, nullptr, nullptr, budget.callback_us);
}

void Runtime::stop() {
    if (L_ && (state_ == State::Running || state_ == State::Paused)) {
        // A failing on_exit is logged and its store is saved by failWith().
        call("on_exit", 0, nullptr, nullptr, budget.exit_us);
        if (L_) {
            int status = LUA_OK;
            in_->cb_name = "store save";
            if (!protectedCall(store_save_c, budget.exit_us, &status))
                plat_->appLog(spec_.id, "store: save raised an error");
        }
    }
    closeVm();
    if (state_ != State::Failed) state_ = State::Idle;
}

}  // namespace rt
