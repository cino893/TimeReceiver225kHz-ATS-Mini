#ifndef ECZAS_APP_DIAG_H
#define ECZAS_APP_DIAG_H

#include <stddef.h>
#include <stdint.h>

/* Diagnostic lines from plan §4.5. Each writer appends CR LF.
 * utc_iso NULL is printed as "-". have_age 0 prints the age as "-".
 * Returns the length including CR LF, or -1.
 */

int eczas_diag_sts(char *buf, size_t cap,
                   const char *utc_iso, int fix,
                   int have_age, int64_t age_s,
                   int adc_min, int adc_max, double adc_rms,
                   double f_if_hz, double cnr_db, double phase_rms_deg);

int eczas_diag_frm(char *buf, size_t cap,
                   int64_t t0_local_us, const uint8_t bytes[12],
                   const char *status, int rs_nerr, double d_deg,
                   int coherent, const char *utc_iso);

int eczas_diag_evt(char *buf, size_t cap, const char *text);

#endif
