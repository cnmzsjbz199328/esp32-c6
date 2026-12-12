#include "../../DeskOS/src/core/idle_power.h"
#include <assert.h>
#include <stdio.h>
using desk::IdleStage;
int main() {
    using desk::idleStage;
    assert(idleStage(594999,0,600,false)==IdleStage::Awake);
    assert(idleStage(595000,0,600,false)==IdleStage::ScreenWarning);
    assert(idleStage(599999,0,600,false)==IdleStage::ScreenWarning);
    assert(idleStage(600000,0,600,false)==IdleStage::ScreenOff);
    assert(idleStage(2389999,0,600,false)==IdleStage::ScreenOff);
    assert(idleStage(2390000,0,600,false)==IdleStage::SleepWarning);
    assert(idleStage(2400000,0,600,false)==IdleStage::Sleep);
    assert(idleStage(2400000,0,600,true)==IdleStage::ScreenOff);
    assert(idleStage(2400000,0,0,false)==IdleStage::Awake);
    assert(idleStage(2390000,2390000,600,false)==IdleStage::Awake);
    assert(idleStage(100,101,600,false)==IdleStage::Awake);
    const uint32_t start=0xffff0000;
    assert(idleStage(start+600000,start,600,false)==IdleStage::ScreenOff);
    assert(idleStage(start+2400000,start,600,false)==IdleStage::Sleep);
    assert(idleStage(5000,0,10,false)==IdleStage::ScreenWarning);
    puts("idle_power: 14 assertions passed");
}
