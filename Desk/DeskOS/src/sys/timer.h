// Global timer service; loop task owns the model and persistence.
#pragma once
#include "../core/timer.h"
namespace sys {
void timerBegin();
void timerInvalidateRetention();
void timerLoop();
void timerSettingsChanged();
bool timerActionValid(const char *action);
void timerCommand(const char *action);
const desk::Timer &timerModel();
bool timerUnknownElapsed();
bool timerAlert();
void timerStatus(char *out, unsigned cap);
}  // namespace sys
