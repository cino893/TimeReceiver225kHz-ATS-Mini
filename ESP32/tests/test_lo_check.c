#include "check.h"
#include "lo_check.h"

int main(void)
{
    CHECK_EQ_INT(lo_divider_ok(0xB100u, 1u, 1u), 1);
    CHECK_EQ_INT(lo_divider_ok(0xB180u, 1u, 1u), 0);
    CHECK_EQ_INT(lo_divider_ok(0xB200u, 1u, 1u), 0);
    CHECK_EQ_INT(lo_divider_ok(0xB100u, 1u, 0u), 0);
    CHECK_EQ_INT(lo_divider_ok(0xB100u, 2u, 1u), 0);
    return check_summary("lo_check");
}
