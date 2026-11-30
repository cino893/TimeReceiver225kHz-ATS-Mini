#include "check.h"
#include "eczas/crc.h"

int main(void)
{
    static const uint8_t msg[] = "123456789";
    uint8_t got;

    got = eczas_crc8(msg, sizeof msg - 1);
    CHECK_EQ_INT(got, 0xF4);
    CHECK_EQ_INT(sizeof msg - 1, 9);

    return check_summary("crc_check_value");
}
