// Temporary screens for features of later phases (replaced in C/D/F).
#include "screens.h"

namespace ui {
Screen *makeStore() { return makeNotice("STORE", "The on-device store arrives in phase F. Use the phone page meanwhile."); }
}  // namespace ui
