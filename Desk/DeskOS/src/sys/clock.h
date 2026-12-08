// Wall clock: SNTP or the phone's time, POSIX TZ (with DST rules).
// Monotonic timing (timers, frame pacing) never uses this clock.
#pragma once

#include <stdint.h>
#include <time.h>

namespace sys {

enum class TimeSource : uint8_t { None = 0, Sntp = 1, Phone = 2, Kept = 3 /* survived a soft reset */ };

void clockBegin();                 // applies the TZ from settings; keeps a valid time across soft resets
void clockApplyTz(const char *tz);
void clockStartSntp();             // after the station got an IP
bool clockSetEpochMs(int64_t epoch_ms, TimeSource src);
bool clockValid();
TimeSource clockSource();
const char *clockSourceName();
int64_t clockLastSyncUnix();       // 0 if never
bool clockLocal(struct tm *out);   // false if not valid
int64_t clockUnix();

}  // namespace sys
