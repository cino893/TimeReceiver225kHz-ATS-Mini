#include "check.h"

#include "eczas_app/nmea.h"

#include <stdio.h>
#include <string.h>

static void expect_sentence(int kind, int64_t unix_sec, int leap60, const char *want)
{
    char buf[128];
    int n = eczas_nmea_rmc(buf, sizeof buf, kind, unix_sec, leap60);

    CHECK(n == (int)strlen(want));
    CHECK(strcmp(buf, want) == 0);
}

int main(void)
{
    int y, mo, d, h, mi, s;

    CHECK(eczas_unix_from_civil(1970, 1, 1, 0, 0, 0) == 0);
    CHECK(eczas_unix_from_civil(2000, 1, 1, 0, 0, 0) == 946684800LL);
    CHECK(eczas_unix_from_civil(2024, 7, 25, 18, 3, 15) == 1721930595LL);
    CHECK(eczas_unix_from_civil(2026, 11, 30, 10, 30, 2) == 1796034602LL);
    CHECK(eczas_unix_from_civil(2017, 1, 1, 0, 0, 0) == 1483228800LL);

    eczas_civil_from_unix(946684800LL, &y, &mo, &d, &h, &mi, &s);
    CHECK(y == 2000 && mo == 1 && d == 1 && h == 0 && mi == 0 && s == 0);
    eczas_civil_from_unix(1721930595LL, &y, &mo, &d, &h, &mi, &s);
    CHECK(y == 2024 && mo == 7 && d == 25 && h == 18 && mi == 3 && s == 15);
    eczas_civil_from_unix(1796034602LL, &y, &mo, &d, &h, &mi, &s);
    CHECK(y == 2026 && mo == 11 && d == 30 && h == 10 && mi == 30 && s == 2);

    expect_sentence(ECZAS_NMEA_ACTIVE, 1721930595LL, 0,
                    "$GPRMC,180315,A,5214.5098,N,02100.0504,E,0.00,000.0,250724,,E,A*09");
    expect_sentence(ECZAS_NMEA_ACTIVE, 1796034602LL, 0,
                    "$GPRMC,103002,A,5214.5098,N,02100.0504,E,0.00,000.0,301126,,E,A*06");
    expect_sentence(ECZAS_NMEA_HOLDOVER, 1796034602LL, 0,
                    "$GPRMC,103002,V,5214.5098,N,02100.0504,E,0.00,000.0,301126,,E,N*1E");
    expect_sentence(ECZAS_NMEA_NONE, 0, 0,
                    "$GPRMC,,V,,,,,,,,,,N*53");

    return check_summary("nmea_format");
}
