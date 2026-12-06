#include "../../DeskOS/src/core/timezone.h"
#include "test_util.h"
int main() {
    const char *good[] = {"UTC0", "CST-8", "<+08>-8", "IST-5:30",
        "ACST-9:30ACDT,M10.1.0,M4.1.0/3", "AEST-10AEDT,M10.1.0,M4.1.0/3",
        "NZST-12NZDT,M9.5.0,M4.1.0/3", "GMT0BST,M3.5.0/1,M10.5.0",
        "CET-1CEST,M3.5.0,M10.5.0/3", "EST5EDT,M3.2.0,M11.1.0",
        "AAA0BBB-1,J60/2,J300/3", "AAA0BBB,59,300"};
    for (auto s : good) CHECK(desk::validPosixTz(s));
    const char *bad[] = {"", "UTC", "A0", "ABC99", "ABC-5:60", "<AB0", "UTC0 garbage",
        "UTC0/abc", "EST5EDT", "EST5EDT,M13.1.0,M11.1.0", "EST5EDT,M3.0.0,M11.1.0",
        "EST5EDT,M3.2.7,M11.1.0", "EST5EDT,J0,J300", "EST5EDT,366,300", "EST5EDT,1/168,300",
        "EST5EDT,1/2:60,300", "EST5EDT,1", "EST5EDT,1,", "UTC0\n", "../etc/passwd"};
    for (auto s : bad) CHECK(!desk::validPosixTz(s));
    CHECK(!desk::validPosixTz(nullptr));
    return test_report("timezone_test");
}
