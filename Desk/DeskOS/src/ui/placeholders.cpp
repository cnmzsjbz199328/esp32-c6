// Temporary screens for features of later phases (replaced in C/D/F).
#include "screens.h"

namespace ui {
Screen *makeClock() { return makeNotice("CLOCK", "The clock arrives in phase D."); }
Screen *makeTimer() { return makeNotice("TIMER", "The timer arrives in phase C."); }
Screen *makeStore() { return makeNotice("STORE", "The on-device store arrives in phase F. Use the phone page meanwhile."); }
}  // namespace ui
