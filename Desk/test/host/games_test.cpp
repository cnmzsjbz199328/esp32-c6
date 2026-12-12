// Headless run of the two default games (Desk/apps/dino, Desk/apps/plane) on
// the host runtime: a scripted player drives N frames with varying dt, pauses,
// overlay pause/resume, restarts after game over, exit + restart with the store.
// SOURCES: DeskOS/src/rt/runtime.cpp
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <string>

#include "../../DeskOS/src/rt/runtime.h"
#include "host_platform.h"
#include "test_util.h"

static std::string g_root, g_repo;

static rt::AppSpec spec_for(const char *id, const char *dir) {
    rt::AppSpec s;
    snprintf(s.id, sizeof(s.id), "%s", id);
    snprintf(s.version, sizeof(s.version), "1.0.0");
    snprintf(s.app_dir, sizeof(s.app_dir), "%s/Desk/apps/%s", g_repo.c_str(), dir);
    snprintf(s.data_dir, sizeof(s.data_dir), "%s/data_%s", g_root.c_str(), dir);
    snprintf(s.entry, sizeof(s.entry), "main.lua");
    mkdir(s.data_dir, 0775);
    s.mem_limit = (getenv("GAMES_MEM_KB") ? atoi(getenv("GAMES_MEM_KB")) : 96) * 1024;   // app.json mem_kb (host is 64-bit: peaks overstate the device)
    s.api = 2; s.caps = rt::CAP_LED;
    s.storage_limit = 1024;    // app.json storage_kb
    return s;
}

static long dir_bytes(const char *dir) {
    long total = 0;
    DIR *d = opendir(dir);
    if (!d) return -1;
    while (dirent *e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        struct stat st;
        std::string p = std::string(dir) + "/" + e->d_name;
        if (stat(p.c_str(), &st) == 0) total += st.st_size;
    }
    closedir(d);
    return total;
}

struct Fixture {
    HostGfx gfx;
    HostPlatform plat;
    rt::Runtime rt{&gfx, &plat};
};

static void play(const char *id, const char *dir, bool hold_style) {
    Fixture f;
    rt::AppSpec s = spec_for(id, dir);
    CHECK_MSG(f.rt.start(s), f.rt.error());
    // Ready screen renders before any key.
    f.rt.frame(33);
    CHECK(f.rt.state() == rt::State::Running);
    CHECK(f.gfx.calls > 20);

    bool held = false;
    int ran = 0, led_window = f.plat.led_calls, led_max_window = 0;
    auto alive = [&] { return f.rt.state() == rt::State::Running || f.rt.state() == rt::State::Paused; };
    for (int i = 0; i < 3000 && alive(); ++i, ++ran) {
        // Scripted player: dino taps/holds periodically, plane holds in bursts.
        const int phase = hold_style ? i % 24 : i % 37;
        const bool want = hold_style ? phase < 11 : phase < 7;
        if (want != held) {
            held = want;
            f.rt.setHeld(held, false);
            f.rt.key('a', held ? "down" : "up");
            if (!held && (hold_style ? 11 : 7) * 33 < 600) f.rt.key('a', "click");
        }
        if (i == 700) f.rt.key('b', "click");                 // pause
        if (i == 760) f.rt.key('b', "click");                 // resume
        if (i == 1200) f.rt.pause();                          // system overlay (timer alarm)
        if (i == 1260) f.rt.resume();
        const uint32_t dt = (i % 97 == 0) ? 250 : (i % 13 == 0 ? 70 : (i % 5 == 0 ? 10 : 33));
        f.rt.frame(dt);
        if ((i+1)%100 == 0) {
            const int calls = f.plat.led_calls - led_window;
            if (calls > led_max_window) led_max_window = calls;
            led_window = f.plat.led_calls;
        }
    }
    CHECK_MSG(f.rt.state() == rt::State::Running, f.rt.error());
    CHECK(ran == 3000);
    const rt::Stats &st = f.rt.stats();
    CHECK(st.frames >= 2900);
    CHECK(st.oom_events == 0);
    CHECK(st.mem_peak < s.mem_limit);
    printf("  %s: frames=%u mem_peak=%u/%u update_max=%uus draw_max=%uus (host, -O1 UBSan)\n", id,
           (unsigned)st.frames, (unsigned)st.mem_peak, (unsigned)s.mem_limit, (unsigned)st.update_us_max,
           (unsigned)st.draw_us_max);
    CHECK(f.plat.led_fx_calls > 0);
    CHECK(f.plat.led_flash_calls > 0);
    // Each danger-band update writes up to 4 Raw calls. This cap rejects per-frame writes.
    CHECK_MSG(led_max_window <= 80, "LED calls bounded per 100 frames");
    printf("  %s: led_calls=%d max_per_100=%d fx=%d flash=%d\n", id,
           f.plat.led_calls,led_max_window,f.plat.led_fx_calls,f.plat.led_flash_calls);
    f.rt.stop();
    CHECK(f.rt.state() == rt::State::Idle);
    const long stored = dir_bytes(s.data_dir);
    CHECK_MSG(stored > 0, "high score store written on exit");

    // Restart: init reads the store, the app keeps running.
    Fixture g;
    CHECK_MSG(g.rt.start(s), g.rt.error());
    for (int i = 0; i < 60; ++i) g.rt.frame(33);
    CHECK(g.rt.state() == rt::State::Running);
    const int ready_calls = g.plat.led_calls;
    for (int i=0;i<100;++i) g.rt.frame(33);
    CHECK_EQ(g.plat.led_calls,ready_calls); // ready breathe does not call Lua LED every frame
    g.rt.stop();
}

int main() {
    char tmpl[] = "/tmp/desk_games_XXXXXX";
    const char *root = mkdtemp(tmpl);
    if (!root) return 2;
    g_root = root;
    char cwd[512];
    if (!getcwd(cwd, sizeof(cwd))) return 2;
    g_repo = std::string(cwd) + "/..";   // run_host_tests.sh runs from Desk/
    play("desk.dino", "dino", false);
    play("desk.plane", "plane", true);
    return test_report("games_test");
}
