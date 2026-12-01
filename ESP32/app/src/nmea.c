#include "eczas_app/nmea.h"

#include <stdio.h>
#include <string.h>

int64_t eczas_unix_from_civil(int year, int month, int day,
                              int hour, int min, int sec)
{
    int64_t y = year;
    int64_t m = month;
    int64_t era, yoe, doy, doe, days;

    y -= m <= 2;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    days = era * 146097 + doe - 719468;
    return days * 86400 + (int64_t)hour * 3600 + (int64_t)min * 60 + sec;
}

void eczas_civil_from_unix(int64_t unix_sec, int *year, int *month, int *day,
                           int *hour, int *min, int *sec)
{
    int64_t days = unix_sec / 86400;
    int64_t rem = unix_sec % 86400;
    int64_t z, era, doe, yoe, y, doy, mp, d, m;

    if (rem < 0) {
        rem += 86400;
        days -= 1;
    }
    if (sec)
        *sec = (int)(rem % 60);
    if (min)
        *min = (int)((rem / 60) % 60);
    if (hour)
        *hour = (int)(rem / 3600);

    z = days + 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += (m <= 2);
    if (year)
        *year = (int)y;
    if (month)
        *month = (int)m;
    if (day)
        *day = (int)d;
}

static uint8_t nmea_xor(const char *body)
{
    uint8_t x = 0;

    for (; *body; body++)
        x = (uint8_t)(x ^ (uint8_t)*body);
    return x;
}

static int finish(char *buf, size_t cap, const char *body)
{
    int n;
    uint8_t cs = nmea_xor(body);

    n = snprintf(buf, cap, "$%s*%02X", body, cs);
    if (n < 0 || (size_t)n >= cap)
        return -1;
    return n;
}

/* Digits with at most one '.', so a bad config string cannot add a field. */
static int coord_ok(const char *s)
{
    size_t n = 0;
    int dots = 0;

    if (!s || !s[0])
        return 0;
    for (; *s; s++) {
        if (++n > 15)
            return 0;
        if (*s == '.') {
            if (++dots > 1)
                return 0;
        } else if (*s < '0' || *s > '9') {
            return 0;
        }
    }
    return 1;
}

int eczas_nmea_rmc_at(char *buf, size_t cap, int kind, int64_t unix_sec, int leap60,
                      const char *lat, char lat_hem, const char *lon, char lon_hem)
{
    char body[128];
    int year = 0, month = 0, day = 0, hour = 0, min = 0, sec = 0;
    int n;
    char status;
    char mode;
    const char *lat_s = coord_ok(lat) ? lat : "5214.5098";
    const char *lon_s = coord_ok(lon) ? lon : "02100.0504";
    char lat_h = (lat_hem == 'N' || lat_hem == 'S') ? lat_hem : 'N';
    char lon_h = (lon_hem == 'E' || lon_hem == 'W') ? lon_hem : 'E';

    if (!buf || cap < 16)
        return -1;

    if (kind == ECZAS_NMEA_NONE)
        return finish(buf, cap, "GPRMC,,V,,,,,,,,,,N");

    if (leap60) {
        eczas_civil_from_unix(unix_sec, &year, &month, &day, &hour, &min, &sec);
        hour = 23;
        min = 59;
        sec = 60;
    } else {
        eczas_civil_from_unix(unix_sec, &year, &month, &day, &hour, &min, &sec);
    }

    if (kind == ECZAS_NMEA_HOLDOVER) {
        status = 'V';
        mode = 'N';
    } else {
        status = 'A';
        mode = 'A';
    }

    n = snprintf(body, sizeof body,
                 "GPRMC,%02d%02d%02d,%c,%s,%c,%s,%c,0.00,000.0,%02d%02d%02d,,E,%c",
                 hour, min, sec, status, lat_s, lat_h, lon_s, lon_h,
                 day, month, (year % 100 + 100) % 100, mode);
    if (n < 0 || (size_t)n >= sizeof body)
        return -1;
    return finish(buf, cap, body);
}

int eczas_nmea_rmc(char *buf, size_t cap, int kind, int64_t unix_sec, int leap60)
{
    return eczas_nmea_rmc_at(buf, cap, kind, unix_sec, leap60, NULL, 0, NULL, 0);
}
