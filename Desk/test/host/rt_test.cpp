// Host tests for the mini-app runtime (sandbox, quotas, budgets, bindings).
// Build/run: bash Desk/test/run_host_tests.sh
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

#include "../../DeskOS/src/rt/runtime.h"
#include "host_platform.h"
#include "test_util.h"

static std::string g_root;

static void write_file(const std::string &path, const std::string &body) {
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) {
        perror(path.c_str());
        exit(2);
    }
    fwrite(body.data(), 1, body.size(), f);
    fclose(f);
}

// Creates app dir with main.lua = src, returns spec.
static rt::AppSpec make_app(const char *id, const std::string &src, uint32_t caps = 0) {
    rt::AppSpec s;
    snprintf(s.id, sizeof(s.id), "%s", id);
    snprintf(s.version, sizeof(s.version), "1.0.0");
    snprintf(s.app_dir, sizeof(s.app_dir), "%s/apps/%s", g_root.c_str(), id);
    snprintf(s.data_dir, sizeof(s.data_dir), "%s/data/%s", g_root.c_str(), id);
    snprintf(s.entry, sizeof(s.entry), "main.lua");
    mkdir(s.app_dir, 0775);
    write_file(std::string(s.app_dir) + "/main.lua", src);
    s.caps = caps;
    return s;
}

struct Fixture {
    HostGfx gfx;
    HostPlatform plat;
    rt::Runtime rt{&gfx, &plat};
};

static void test_counter_and_store() {
    Fixture f;
    const char *src = R"(
        local n = 0
        function init() n = store.get("n", 0) end
        function on_key(k, kind) if k == "a" and kind == "click" then n = n + 1 end end
        function update(dt) assert(type(dt) == "number") end
        function draw() gfx.clear(0); gfx.text("N=" .. n, 10, 10, gfx.rgb(255,255,255), 2) end
        function on_exit() store.set("n", n) end
    )";
    rt::AppSpec s = make_app("t.counter", src);
    CHECK(f.rt.start(s));
    CHECK(f.rt.state() == rt::State::Running);
    f.rt.frame(33);
    CHECK(f.gfx.last_text == "N=0");
    f.rt.key('a', "click");
    f.rt.key('a', "click");
    f.rt.frame(33);
    CHECK(f.gfx.last_text == "N=2");
    f.rt.stop();
    CHECK(f.rt.state() == rt::State::Idle);
    CHECK_EQ(f.rt.stats().mem_used, 0u);
    // restart: store persisted
    CHECK(f.rt.start(s));
    f.rt.frame(33);
    CHECK(f.gfx.last_text == "N=2");
    f.rt.stop();
}

static void expect_fail(const char *name, const std::string &src, rt::Fail want, const char *msg_part,
                        int max_ms = 2000, int frames = 3) {
    fprintf(stderr, "- %s\n", name);
    Fixture f;
    rt::AppSpec s = make_app(name, src);
    const int64_t t0 = f.plat.nowUs();
    bool started = f.rt.start(s);
    for (int i = 0; started && i < frames && f.rt.state() == rt::State::Running; ++i) f.rt.frame(33);
    const int64_t ms = (f.plat.nowUs() - t0) / 1000;
    CHECK_MSG(f.rt.state() == rt::State::Failed, name);
    CHECK_MSG(f.rt.fail() == want, (std::string(name) + " got " + rt::failName(f.rt.fail()) + ": " + f.rt.error()).c_str());
    if (msg_part) CHECK_MSG(strstr(f.rt.error(), msg_part) != nullptr, (std::string(name) + ": " + f.rt.error()).c_str());
    CHECK_MSG(ms <= max_ms, (std::string(name) + " took " + std::to_string(ms) + " ms").c_str());
    CHECK_MSG(f.rt.stats().mem_used == 0, name);  // VM closed, all memory returned
    f.rt.stop();
}

static void test_failures() {
    expect_fail("t.syntax", "function update( x\n", rt::Fail::Syntax, "main.lua:");
    expect_fail("t.rterr", "function update(dt)\n local t = nil\n return t.x\nend\n", rt::Fail::Runtime,
                "main.lua:3");
    expect_fail("t.errobj", "function update() error({}) end", rt::Fail::Runtime, "table value");
    expect_fail("t.loop", "function update() while true do end end", rt::Fail::Timeout, "update", 600);
    expect_fail("t.initloop", "function init() while true do end end", rt::Fail::Timeout, "init", 1500);
    expect_fail("t.toploop", "while true do end", rt::Fail::Timeout, "main chunk", 1500);
    expect_fail("t.sharedinit",
                "local t=sys.millis() while sys.millis()-t < 600 do end "
                "function init() local t=sys.millis() while sys.millis()-t < 600 do end end",
                rt::Fail::Timeout, nullptr, 1250);
    expect_fail("t.pcallloop",
                "function update() while true do pcall(function() while true do end end) end end",
                rt::Fail::Timeout, nullptr, 600);
    expect_fail("t.xpcallloop",
                "function update() while true do xpcall(function() while true do end end, function(e) return e end) end end",
                rt::Fail::Timeout, nullptr, 600);
    expect_fail("t.oom", "function update() local t = {} while true do t[#t+1] = string.rep('x', 1000) .. #t end end",
                rt::Fail::Memory, nullptr, 1000);
    expect_fail("t.oompcall",
                "function update() while true do pcall(function() local t={} while true do t[#t+1]={} end end) end end",
                rt::Fail::Timeout, nullptr, 800);
    expect_fail("t.bigrep", "function update() local s = string.rep('x', 1 << 24) end", rt::Fail::Memory, nullptr);
    expect_fail("t.patbomb",
                "function update() string.find(string.rep('a', 20000), '.-.-.-.-.-b') end",
                rt::Fail::Runtime, "pattern too complex", 1500);
    expect_fail("t.findbomb",
                "function update() string.find(string.rep('a', 20000), string.rep('a', 5000) .. 'b', 1, true) end",
                rt::Fail::Runtime, "work limit", 1500);
    expect_fail("t.nest", "return " + std::string(300, '(') + "1" + std::string(300, ')'), rt::Fail::Syntax,
                "C stack overflow");
    expect_fail("t.recurse", "local function f(n) return 1 + f(n + 1) end function update() f(1) end",
                rt::Fail::Memory, nullptr);  // the 64 KB quota ends deep recursion first
    expect_fail("t.coord", "function draw() gfx.fill_rect(0, 0, 1e9, 10, 0) end", rt::Fail::Runtime,
                "out of range");
    expect_fail("t.binary", std::string("\x1bLua\x54\x00", 6), rt::Fail::Syntax, "binary");
    expect_fail("t.gcloop",
                "function update() setmetatable({}, {__gc = function() while true do end end}) collectgarbage() end",
                rt::Fail::Runtime, "__gc", 1000);
    expect_fail("t.closeloop",
                "function update() local x <close> = setmetatable({}, {__close = function() while true do end end}) end",
                rt::Fail::Timeout, nullptr, 600);
}

static void test_api_and_load() {
    {
        Fixture f;
        rt::AppSpec s = make_app("t.api3", "function init() end");
        s.api = 3;
        CHECK(!f.rt.start(s));
        CHECK(f.rt.fail() == rt::Fail::Api);
    }
    {
        Fixture f;
        rt::AppSpec s = make_app("t.noentry", "function init() end");
        snprintf(s.entry, sizeof(s.entry), "missing.lua");
        CHECK(!f.rt.start(s));
        CHECK(f.rt.fail() == rt::Fail::Load);
    }
    {
        Fixture f;  // oversize script
        rt::AppSpec s = make_app("t.huge", "-- " + std::string(140 * 1024, 'x') + "\n");
        CHECK(!f.rt.start(s));
        CHECK(f.rt.fail() == rt::Fail::Load);
    }
}

static void test_sandbox() {
    Fixture f;
    const char *src = R"(
        function init()
            assert(io == nil, "io") assert(os == nil, "os") assert(debug == nil, "debug")
            assert(load == nil, "load") assert(dofile == nil, "dofile") assert(loadfile == nil, "loadfile")
            assert(package == nil, "package") assert(string.dump == nil, "dump") assert(coroutine == nil, "co")
            assert(led == nil, "led without cap")
            assert(sys.api == 2)
            assert(sys.app_id == "t.sandbox")
            local m = require("util")
            assert(m.twice(21) == 42)
            assert(require("util") == m, "cached")
            local ok, err = pcall(require, "../escape")
            assert(not ok and tostring(err):find("invalid path"), tostring(err))
            ok, err = pcall(require, "nothere")
            assert(not ok and tostring(err):find("not found"), tostring(err))
            ok, err = pcall(collectgarbage, "stop")
            assert(not ok)
            assert(type(collectgarbage("count")) == "number")
            assert(gfx.rgb(255, 0, 0) == 0xF800)
            assert(gfx.text_width("abc", 2) == 36)
            assert(input.held("a") == false)
            ok = pcall(input.held, "c")
            assert(not ok)
            assert(sys.time() == nil)
            local r = sys.random(3, 5) assert(r >= 3 and r <= 5)
            print("hello", 1, true)
        end
    )";
    rt::AppSpec s = make_app("t.sandbox", src);
    write_file(std::string(s.app_dir) + "/util.lua", "return { twice = function(x) return x * 2 end }");
    const bool ok = f.rt.start(s);
    CHECK_MSG(ok, f.rt.error());
    CHECK(f.plat.logged("hello 1 true"));
    f.rt.stop();
}

static void test_led_cap_and_input() {
    Fixture f;
    const char *src = R"(
        local seen = ""
        function on_key(k, kind) seen = seen .. k .. ":" .. kind .. ";" end
        function update() if input.held("a") then led.set(2, 10, 20, 30) end end
        function draw() gfx.text(seen, 0, 0, 0xFFFF) end
    )";
    rt::AppSpec s = make_app("t.led", src, rt::CAP_LED);
    CHECK(f.rt.start(s));
    f.rt.key('a', "down");
    f.rt.frame(33);
    CHECK(f.plat.led[2][1] == 20);
    f.rt.key('a', "up");
    f.rt.key('b', "click");
    f.rt.frame(33);
    CHECK(f.gfx.last_text == "a:down;a:up;b:click;");
    f.rt.stop();
}

static void test_led_api2() {
    Fixture f;
    f.plat.fake_us = 1234000;
    auto s = make_app("t.ledfx", R"(
        local action=0
        function init()
            assert(sys.api == 2)
            for _,name in ipairs({'progress','busy','breathe','flash','stop'}) do assert(type(led[name])=='function') end
            for _,f in ipairs({function() led.progress(0/0,1,2,3) end,
                function() led.busy({},2,3) end, function() led.breathe(1,2,3,1/0) end,
                function() led.flash(1,2,3,{}) end}) do assert(not pcall(f)) end
            led.progress(2,-1,300,10.9)
        end
        function on_key(k)
            action=action+1
            if action==1 then led.breathe(1,2,3,5); led.flash(9,8,7,99)
            elseif action==2 then led.set(0,4,5,6)
            elseif action==3 then led.progress(-1,1,2,3)
            elseif action==4 then led.breathe(1,2,3)
            elseif action==5 then led.breathe(1,2,3,99999)
            elseif action==6 then led.flash(1,2,3,0)
            elseif action==7 then led.stop()
            end
        end
    )",rt::CAP_LED);
    s.api=2; CHECK_MSG(f.rt.start(s),f.rt.error());
    CHECK_EQ(f.plat.led_base.fx,desk::Fx::Progress); CHECK_EQ(f.plat.led_base.frac_q15,32768);
    CHECK_EQ(f.plat.led_base.color.r,0); CHECK_EQ(f.plat.led_base.color.g,255); CHECK_EQ(f.plat.led_base.color.b,10);
    CHECK_EQ(f.plat.led_base.start_ms,1234);
    f.rt.key('a',"click"); CHECK_EQ(f.plat.led_base.fx,desk::Fx::Breathe);
    CHECK_EQ(f.plat.led_base.period_ms,600); CHECK_EQ(f.plat.led_flashes.back().count,3);
    CHECK_EQ(f.plat.led_flashes.back().start_ms,1234);
    f.rt.key('a',"click"); CHECK_EQ(f.plat.led_base.fx,desk::Fx::Raw);
    f.rt.key('a',"click"); CHECK_EQ(f.plat.led_base.frac_q15,0);
    f.rt.key('a',"click"); CHECK_EQ(f.plat.led_base.period_ms,2000);
    f.rt.key('a',"click"); CHECK_EQ(f.plat.led_base.period_ms,10000);
    f.rt.key('a',"click"); CHECK_EQ(f.plat.led_flashes.back().count,1);
    CHECK_EQ(f.plat.led_base.fx,desk::Fx::Breathe); // flash did not replace base
    f.rt.key('a',"click"); CHECK_EQ(f.plat.led_base.fx,desk::Fx::Raw);
    f.rt.stop();
    // API 1 still gets the compatible table; no capability gets no table (sandbox test).
    s.api=1; CHECK(f.rt.start(s)); f.rt.stop();
}

static void test_store_quota() {
    Fixture f;
    const char *src = R"(
        function init()
            local ok, err = pcall(store.set, "bad key!", 1)
            assert(not ok)
            ok, err = pcall(store.set, "k", {})
            assert(not ok)
            ok, err = pcall(store.set, "k", string.rep("x", 1025))
            assert(not ok)
            -- fill to the 8 KB quota
            local i = 0
            while true do
                i = i + 1
                ok, err = pcall(store.set, "k" .. i, string.rep("y", 500))
                if not ok then break end
            end
            assert(tostring(err):find("quota"), tostring(err))
            assert(i > 10 and i < 20, i)
            store.set("k1", nil)  -- deleting frees space
            store.set("k1", string.rep("z", 400))
            store.set("pi", 3.25) store.set("flag", true) store.set("txt", "a\nb\\c\td")
            assert(store.save())
        end
    )";
    rt::AppSpec s = make_app("t.quota", src);
    CHECK_MSG(f.rt.start(s), f.rt.error());
    f.rt.stop();
    Fixture g;
    const char *src2 = R"(
        function init()
            assert(store.get("pi") == 3.25) assert(store.get("flag") == true)
            assert(store.get("txt") == "a\nb\\c\td")
            assert(#store.get("k1") == 400)
            assert(store.get("nothing", 7) == 7)
            assert(#store.keys() > 10)
        end
    )";
    write_file(std::string(s.app_dir) + "/main.lua", src2);
    CHECK_MSG(g.rt.start(s), g.rt.error());
    g.rt.stop();
}

static void test_store_saved_on_failure() {
    Fixture f;
    rt::AppSpec s = make_app("t.savefail", "function update() store.set('best', 99) error('boom') end");
    CHECK(f.rt.start(s));
    f.rt.frame(33);
    CHECK(f.rt.fail() == rt::Fail::Runtime);
    Fixture g;
    write_file(std::string(s.app_dir) + "/main.lua", "function init() assert(store.get('best') == 99) end");
    CHECK_MSG(g.rt.start(s), g.rt.error());
    g.rt.stop();
}

static void test_exit_loop_bounded() {
    Fixture f;
    rt::AppSpec s = make_app("t.exitloop", "function on_exit() store.set('x', 1) while true do end end");
    CHECK(f.rt.start(s));
    const int64_t t0 = f.plat.nowUs();
    f.rt.stop();
    const int64_t ms = (f.plat.nowUs() - t0) / 1000;
    CHECK_MSG(ms < 600, std::to_string(ms).c_str());
    Fixture g;
    write_file(std::string(s.app_dir) + "/main.lua", "function init() assert(store.get('x') == 1) end");
    CHECK_MSG(g.rt.start(s), g.rt.error());
    g.rt.stop();
}

static void test_heap_floor() {
    Fixture f;
    f.plat.free_heap = 40 * 1024;  // below the 48 KB floor: nothing can be allocated
    rt::AppSpec s = make_app("t.floor", "function init() end");
    CHECK(!f.rt.start(s));
    CHECK(f.rt.fail() == rt::Fail::Memory);
}

static void test_exit_request_and_fps() {
    Fixture f;
    rt::AppSpec s = make_app("t.exit", "function init() sys.set_fps(100) end function update() sys.exit() end");
    CHECK(f.rt.start(s));
    CHECK_EQ(f.rt.fpsTarget(), 30);
    f.rt.frame(33);
    CHECK(f.rt.exitRequested());
    f.rt.stop();
}

static void test_log_rate_limit() {
    Fixture f;
    rt::AppSpec s = make_app("t.spam", "function update() for i = 1, 1000 do print('spam', i) end end");
    CHECK(f.rt.start(s));
    f.rt.frame(33);
    CHECK_MSG(f.plat.logs.size() <= 21, std::to_string(f.plat.logs.size()).c_str());
    f.rt.stop();
}

static void test_image() {
    Fixture f;
    rt::AppSpec s = make_app("t.image", R"(
        local img
        function init()
            img = gfx.image("dot.r565")
            assert(getmetatable(img) == "protected image")
            assert(not pcall(setmetatable, img, {}))
            local second = gfx.image("dot.r565")
            assert(getmetatable(second) == "protected image")
            local w, h = gfx.image_size(img)
            assert(w == 2 and h == 1)
            collectgarbage("collect")
        end
        function draw() gfx.clear(0) gfx.draw(img, 5, 6) gfx.draw(img, 5, 7, 0x001F) end
    )");
    std::string px("R565\x02\x00\x01\x00\x00\xF8\x1F\x00", 12);
    write_file(std::string(s.app_dir) + "/dot.r565", px);
    CHECK_MSG(f.rt.start(s), f.rt.error());
    f.rt.frame(33);
    CHECK_EQ(f.gfx.fb[6 * 128 + 5], 0xF800);
    CHECK_EQ(f.gfx.fb[6 * 128 + 6], 0x001F);
    CHECK_EQ(f.gfx.fb[7 * 128 + 6], 0);  // keyed out
    f.rt.stop();
}

static void test_binding_bounds() {
    Fixture f;
    auto s = make_app("t.bounds", R"(
        function init()
            assert(store.get('missing') == nil)
            assert(store.get('missing', 123) == 123)
            store.set('deleted', true)
            store.set('deleted', nil)
            assert(store.get('deleted') == nil)
            for i = 1, 100 do
                local n = sys.random(-2147483648, 2147483647)
                assert(n >= -2147483648 and n <= 2147483647)
                assert(sys.random(-2147483648, -2147483648) == -2147483648)
                assert(sys.random(2147483647, 2147483647) == 2147483647)
            end
            assert(not pcall(gfx.rgb, 0/0, 1, 2))
            assert(not pcall(gfx.rgb, math.huge, 1, 2))
            assert(not pcall(collectgarbage, "step", -1))
            assert(not pcall(collectgarbage, "step", 65))
            assert(not pcall(collectgarbage, "step", 2147483647))
            collectgarbage("step", 0)
            collectgarbage("step", 64)
        end
    )");
    CHECK_MSG(f.rt.start(s), f.rt.error());
    f.rt.stop();
    CHECK_EQ(f.rt.stats().mem_used, 0);
}

static void test_pause_resume() {
    Fixture f;
    rt::AppSpec s = make_app("t.pause", R"(
        local log = ""
        function on_pause() log = log .. "P" end
        function on_resume() log = log .. "R" end
        function draw() gfx.text(log, 0, 0, 1) end
    )");
    CHECK(f.rt.start(s));
    f.rt.pause();
    CHECK(f.rt.state() == rt::State::Paused);
    f.rt.frame(33);  // ignored while paused
    f.rt.resume();
    f.rt.frame(33);
    CHECK(f.gfx.last_text == "PR");
    f.rt.stop();
}

static void test_host_budget_and_cache() {
    struct SlowGfx : HostGfx {
        HostPlatform *platform;
        void fillScreen(uint16_t c) override {
            HostGfx::fillScreen(c);
            platform->offset_us += 300000;
        }
    } gfx;
    struct BlindFastClock : HostPlatform {
        bool budgetExpired(int64_t) override { return false; }
    } platform;
    gfx.platform = &platform;
    rt::Runtime runtime(&gfx, &platform);
    auto spec = make_app("t.hostbudget", "function draw() gfx.clear(0) end");
    CHECK(runtime.start(spec));
    runtime.frame(33);
    CHECK(runtime.fail() == rt::Fail::Timeout);
    CHECK(strstr(runtime.error(), "time budget") != nullptr);
    CHECK_EQ(runtime.stats().mem_used, 0);

    expect_fail("t.drawquota",
                "function update() for i=1,2000 do gfx.pixel(0,0,1) end end "
                "function draw() for i=1,2100 do gfx.pixel(0,0,1) end end",
                rt::Fail::Timeout, "drawing quota");
    Fixture f;
    auto stable = make_app("t.hostcache", R"(
        function init()
            local iterator = pairs({})
            assert(iterator == next)
            for i=1,1000 do
                local n=0
                for _ in string.gmatch('abc', '.') do n=n+1 end
                assert(n == 3)
                if i % 20 == 0 then collectgarbage('collect') end
            end
        end
        function draw() for i=1,4000 do gfx.pixel(0,0,1) end end
    )");
    CHECK_MSG(f.rt.start(stable), f.rt.error());
    for (int i = 0; i < 3; ++i) f.rt.frame(33);
    CHECK(f.rt.state() == rt::State::Running);
    f.rt.stop();
}

static void test_saved_data_limits() {
    Fixture f;
    auto spec = make_app("t.savedlimits", R"(
        function init()
            store.set('binary', 'a\0b')
            store.set('one', string.rep('x', 600))
            assert(store.save())
            store.set('two', string.rep('y', 600))
            assert(not store.save())
        end
    )");
    CHECK_MSG(f.rt.start(spec), f.rt.error());
    f.rt.stop();  // lifecycle save must bypass explicit-save throttling
    write_file(std::string(spec.app_dir) + "/main.lua", R"(
        function init()
            assert(store.get('binary') == 'a\0b')
            assert(#store.get('two') == 600)
        end
    )");
    Fixture g;
    CHECK_MSG(g.rt.start(spec), g.rt.error());
    g.rt.stop();
    spec.storage_limit = 1024;
    Fixture small;
    CHECK(!small.rt.start(spec));
    CHECK(strstr(small.rt.error(), "storage quota") != nullptr);
    spec.storage_limit = 8192;
    Fixture restored;
    CHECK_MSG(restored.rt.start(spec), restored.rt.error());
    restored.rt.stop();  // failed quota downgrade must preserve the original file
    write_file(std::string(spec.data_dir) + "/store.kv", "DSKV1\nsbig=" + std::string(1025, 'x') + "\n");
    Fixture oversized;
    CHECK(!oversized.rt.start(spec));
    CHECK(strstr(oversized.rt.error(), "saved string") != nullptr);
}

static void test_io_budget() {
    Fixture f;
    auto spec = make_app("t.iobudget", R"(
        function update()
            for i=1,80 do
                local img = gfx.image('tile.r565')
                img = nil
                collectgarbage('collect')
            end
        end
    )");
    std::string image("R565\x40\x00\x40\x00", 8);
    image += std::string(64 * 64 * 2, '\0');
    write_file(std::string(spec.app_dir) + "/tile.r565", image);
    CHECK_MSG(f.rt.start(spec), f.rt.error());
    f.rt.frame(33);
    CHECK(f.rt.fail() == rt::Fail::Timeout);
    CHECK(strstr(f.rt.error(), "IO quota") != nullptr);
    CHECK_EQ(f.rt.stats().mem_used, 0);
}

int main() {
    char tmpl[] = "/tmp/desk_rt_XXXXXX";
    const char *d = mkdtemp(tmpl);
    if (!d) return 2;
    g_root = d;
    mkdir((g_root + "/apps").c_str(), 0775);
    mkdir((g_root + "/data").c_str(), 0775);

    test_counter_and_store();
    test_failures();
    test_api_and_load();
    test_sandbox();
    test_led_cap_and_input();
    test_led_api2();
    test_store_quota();
    test_store_saved_on_failure();
    test_exit_loop_bounded();
    test_heap_floor();
    test_exit_request_and_fps();
    test_log_rate_limit();
    test_image();
    test_binding_bounds();
    test_pause_resume();
    test_host_budget_and_cache();
    test_saved_data_limits();
    test_io_budget();

    std::string cmd = "rm -rf '" + g_root + "'";
    if (system(cmd.c_str()) != 0) fprintf(stderr, "cleanup failed\n");
    return test_report("rt_test");
}
