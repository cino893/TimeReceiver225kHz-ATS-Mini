#ifndef ECZAS_APP_NMEA_H
#define ECZAS_APP_NMEA_H

#include <stddef.h>
#include <stdint.h>

/* GPRMC sentences from plan §4.5 / vectors D in §3.10.
 * The buffer receives the sentence without CR LF. Returns the length,
 * or -1 if the buffer is too small.
 *
 * ECZAS_NMEA_NONE     $GPRMC,,V,,,,,,,,,,N*53
 * ECZAS_NMEA_ACTIVE   status A, mode A, time filled
 * ECZAS_NMEA_HOLDOVER status V, mode N, time filled (24 h without a frame)
 *
 * leap60 formats 23:59:60 on the civil date of unix_sec (pass the POSIX
 * second 23:59:59). Position defaults to the Warsaw vector; pass NULL
 * hem/lat to keep that default. A coordinate that is not digits with at
 * most one '.' (15 characters max), or a hemisphere other than N/S and
 * E/W, also falls back to the default so it cannot add an NMEA field.
 */

enum {
    ECZAS_NMEA_NONE = 0,
    ECZAS_NMEA_ACTIVE = 1,
    ECZAS_NMEA_HOLDOVER = 2
};

int64_t eczas_unix_from_civil(int year, int month, int day,
                              int hour, int min, int sec);

void eczas_civil_from_unix(int64_t unix_sec, int *year, int *month, int *day,
                           int *hour, int *min, int *sec);

int eczas_nmea_rmc(char *buf, size_t cap, int kind, int64_t unix_sec, int leap60);

int eczas_nmea_rmc_at(char *buf, size_t cap, int kind, int64_t unix_sec, int leap60,
                      const char *lat, char lat_hem, const char *lon, char lon_hem);

#endif
