#include "../../DeskOS/src/core/pair_window.h"
#include "test_util.h"
int main() {
    desk::PairWindow p;
    using S = desk::PairWindow::Start;
    CHECK(!p.active(0));
    CHECK(p.start(0) == S::New);
    for (unsigned i = 1; i <= 4; ++i) {
        CHECK(!p.wrong(i * 4000));
        CHECK(p.start(i * 4000) == S::Existing);
        CHECK_EQ(p.remaining(i * 4000), 120000 - i * 4000);
    }
    CHECK(p.wrong(20000));
    CHECK(p.start(79999) == S::Locked);
    CHECK(p.start(80000) == S::New);
    CHECK(!p.active(200000));
    CHECK(p.start(200000) == S::New);
    p.close();
    CHECK(!p.active(200001));
    CHECK(p.start(0xfffffff0u) == S::New);
    CHECK(p.active(100));
    for (int i = 0; i < 4; ++i) CHECK(!p.wrong(100));
    CHECK(p.wrong(100));
    CHECK(p.locked(60099));
    CHECK(!p.locked(60100));
    return test_report("pair_window_test");
}
