// Mini-app runtime: one sandboxed Lua 5.4 state per foreground app.
//
// Guarantees (see Desk/docs/02_APP_API.md):
//  - memory: every Lua allocation is counted against AppSpec::mem_limit, and
//    no allocation may push the system heap below Budget::heap_floor;
//  - time: every call into the script (init/update/draw/on_key/on_exit, and
//    module loading) runs under a deadline checked every 1000 VM instructions;
//    once a deadline passes the app is "killed" and pcall/xpcall cannot catch it;
//  - surface: only text chunks are loaded, no io/os/debug/package/load;
//  - failures never reset the device: they end in State::Failed with a reason
//    and a bounded message, and the VM is closed so all memory is returned.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "rt_platform.h"
#include "../core/pkg.h"

struct lua_State;

namespace rt {

constexpr int kApiVersion = desk::kHostApi;

enum : uint32_t {
    CAP_LED = 1u << 0,
};

struct AppSpec {
    char id[41] = {};
    char version[16] = {};
    char app_dir[96] = {};   // absolute path of program files
    char data_dir[96] = {};  // absolute path of private data (separate from program)
    char entry[65] = {};     // entry script, relative to app_dir (<= 64 chars)
    uint32_t mem_limit = 64 * 1024;
    uint32_t storage_limit = 8 * 1024;
    uint32_t caps = 0;
    int api = 1;
};

enum class State : uint8_t { Idle, Running, Paused, Failed };

enum class Fail : uint8_t {
    None,
    Api,       // app needs a newer runtime API
    Load,      // entry file missing / unreadable / too large
    Syntax,    // compile error
    Runtime,   // uncaught Lua error
    Timeout,   // deadline exceeded (killed)
    Memory,    // out of memory at top level
};

const char *failName(Fail f);

struct Stats {
    uint32_t mem_used = 0;
    uint32_t mem_peak = 0;
    uint32_t mem_limit = 0;
    uint32_t oom_events = 0;     // allocations refused (quota or heap floor)
    uint32_t frames = 0;
    uint32_t update_us_last = 0, draw_us_last = 0;
    uint32_t update_us_max = 0, draw_us_max = 0;
    uint64_t update_us_sum = 0, draw_us_sum = 0;
    uint32_t hook_ticks = 0;     // x1000 VM instructions
    uint32_t init_us = 0;
    uint32_t store_bytes = 0;
};

struct Budget {
    uint32_t init_us = 1000000;
    uint32_t callback_us = 250000;
    uint32_t exit_us = 200000;
    uint32_t heap_floor = 48 * 1024;
};

class Runtime {
public:
    Runtime(Gfx *gfx, Platform *plat);
    ~Runtime();

    // Loads the entry script and runs it plus init(). On failure the state is
    // Failed and error()/fail() describe why; the VM is already closed.
    bool start(const AppSpec &spec);
    // update(dt) then draw(); no-op unless Running.
    void frame(uint32_t dt_ms);
    // key: 'a' or 'b'; kind: "down" | "up" | "click" | "long" (static strings).
    void key(char key, const char *kind);
    // Raw held state for input.held(); the host updates it every loop.
    void setHeld(bool a, bool b);
    void pause();
    void resume();
    // on_exit (bounded), store flush, lua_close. Safe in any state.
    void stop();

    State state() const { return state_; }
    Fail fail() const { return fail_; }
    const char *error() const { return error_; }
    bool exitRequested() const { return exit_requested_; }
    int fpsTarget() const { return fps_; }
    const Stats &stats() const { return stats_; }
    const AppSpec &spec() const { return spec_; }

    Budget budget;

    // ---- used by the C bindings (runtime.cpp); not part of the host API ----
    struct Internal;
    Internal *in() { return in_; }

private:
    // Runs global `name` with up to two integer/static-string args in protected
    // mode under a deadline. Returns false (and fails the app) on error.
    bool call(const char *name, int n, const intptr_t *iargs, const char *const *sargs,
              uint32_t limit_us);
    bool protectedCall(int (*fn)(lua_State *), uint32_t limit_us, int *status_out);
    void failFromStatus(int status, const char *what);
    void failWith(Fail f, const char *msg);
    void closeVm();

    Gfx *gfx_;
    Platform *plat_;
    lua_State *L_ = nullptr;
    Internal *in_ = nullptr;
    AppSpec spec_{};
    State state_ = State::Idle;
    Fail fail_ = Fail::None;
    char error_[320] = {};
    bool exit_requested_ = false;
    int fps_ = 30;
    Stats stats_{};
};

}  // namespace rt
