// Foreground mini-app host (loop task only): launch/stop, frame pacing,
// key routing and performance counters around rt::Runtime.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../rt/runtime.h"

namespace app {

struct Perf {
    uint32_t frames = 0;
    uint32_t window_ms = 0;
    uint64_t upd_sum = 0, drw_sum = 0, fl_sum = 0;
    uint32_t upd_max = 0, drw_max = 0, fl_max = 0;
    uint32_t key_lat_max = 0;  // edge timestamp -> end of the frame that showed it
    uint32_t fps10 = 0;        // over the last closed window
    uint32_t upd_avg = 0, drw_avg = 0, fl_avg = 0;
};

bool launch(const char *id, char *err, size_t errlen);
// Stops the app (on_exit, store save, VM close). Safe when nothing runs.
void stop(const char *why);
bool active();                     // Running or Paused
rt::Runtime &runtime();
const char *activeId();
const char *activeName();
// Runs update+draw if a frame is due. Returns true if the canvas changed.
bool frameDue(uint32_t now_ms);
void runFrame(uint32_t now_ms);
void noteFlush(uint32_t flush_us);
void key(char key, const char *kind, uint32_t edge_ms, uint32_t measurement = 0);
void setHeld(bool a, bool b);
const Perf &perf();
void perfLog(uint32_t now_ms, bool force = false);  // force closes even an incomplete window

// Recent app log lines for the phone page (ring of 16).
size_t recentLog(char *out, size_t cap);

}  // namespace app
