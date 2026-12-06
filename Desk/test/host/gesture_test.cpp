// SOURCES:
#include "../../DeskOS/src/core/gesture.h"
#include "test_util.h"

using desk::Gesture;

int main() {
    {  // short press -> DOWN, UP|CLICK
        Gesture g;
        CHECK_EQ(g.onDown(100), Gesture::DOWN);
        CHECK_EQ(g.poll(300, 600), 0);
        CHECK_EQ(g.onUp(350, 600), Gesture::UP | Gesture::CLICK);
    }
    {  // long press -> LONG once while held, no CLICK on release
        Gesture g;
        g.onDown(0);
        CHECK_EQ(g.poll(599, 600), 0);
        CHECK_EQ(g.poll(600, 600), Gesture::LONG);
        CHECK_EQ(g.poll(2000, 600), 0);
        CHECK_EQ(g.onUp(2100, 600), Gesture::UP);
    }
    {  // app B: click < 600 ms, exit LONG at 1000 ms, release in between -> nothing
        Gesture g;
        g.onDown(0);
        CHECK_EQ(g.poll(800, 1000), 0);
        CHECK_EQ(g.onUp(800, 600), Gesture::UP);
    }
    {  // timestamps are edge times: a late poll still classifies by edge time
        Gesture g;
        g.onDown(1000);
        CHECK_EQ(g.onUp(1200, 600), Gesture::UP | Gesture::CLICK);
    }
    {  // duplicate edges ignored
        Gesture g;
        CHECK_EQ(g.onUp(5, 600), 0);
        g.onDown(10);
        CHECK_EQ(g.onDown(20), 0);
    }
    {  // swallow: no click/long after a screen change
        Gesture g;
        g.onDown(0);
        g.swallow();
        CHECK_EQ(g.poll(5000, 600), 0);
        CHECK_EQ(g.onUp(100, 600), Gesture::UP);
    }
    {  // millis() wrap
        Gesture g;
        g.onDown(0xFFFFFF00u);
        CHECK_EQ(g.poll(0xFFFFFF00u + 700, 600), Gesture::LONG);
        g.onUp(0x100, 600);
        g.onDown(0xFFFFFFF0u);
        CHECK_EQ(g.onUp(0x20, 600), Gesture::UP | Gesture::CLICK);
    }
    {  // slow loop: release seen after the long threshold; judging at the release edge time first
        Gesture g;
        g.onDown(1000);
        CHECK_EQ(g.poll(1960, 1000), 0);              // last loop before the release
        CHECK_EQ(g.poll(2150, 1000), Gesture::LONG);  // poll(edge time of the release)
        CHECK_EQ(g.onUp(2150, 600), Gesture::UP);     // ...so no click follows
    }
    return test_report("gesture_test");
}
