#include "eczas_app/diag.h"

#include <stdio.h>

static int finish(char *buf, size_t cap, int n)
{
    if (n < 0 || (size_t)n + 2 >= cap)
        return -1;
    buf[n++] = '\r';
    buf[n++] = '\n';
    buf[n] = 0;
    return n;
}

int eczas_diag_sts(char *buf, size_t cap,
                   const char *utc_iso, int fix,
                   int have_age, int64_t age_s,
                   int adc_min, int adc_max, double adc_rms,
                   double f_if_hz, double cnr_db, double phase_rms_deg)
{
    int n;
    const char *utc = (utc_iso && utc_iso[0]) ? utc_iso : "-";
    char age[32];

    if (!buf || cap < 8)
        return -1;
    if (have_age)
        snprintf(age, sizeof age, "%lld", (long long)age_s);
    else
        snprintf(age, sizeof age, "-");

    n = snprintf(buf, cap,
                 "STS,%s,%d,%s,%d,%d,%.1f,%.2f,%.1f,%.1f",
                 utc, fix ? 1 : 0, age,
                 adc_min, adc_max, adc_rms,
                 f_if_hz, cnr_db, phase_rms_deg);
    return finish(buf, cap, n);
}

int eczas_diag_frm(char *buf, size_t cap,
                   int64_t t0_local_us, const uint8_t bytes[12],
                   const char *status, int rs_nerr, double d_deg,
                   int coherent, const char *utc_iso)
{
    int n;
    const char *utc = (utc_iso && utc_iso[0]) ? utc_iso : "-";
    const char *st = status ? status : "?";

    if (!buf || !bytes || cap < 8)
        return -1;
    n = snprintf(buf, cap,
                 "FRM,%lld,%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X,%s,%d,%.1f,%c,%s",
                 (long long)t0_local_us,
                 bytes[0], bytes[1], bytes[2], bytes[3],
                 bytes[4], bytes[5], bytes[6], bytes[7],
                 bytes[8], bytes[9], bytes[10], bytes[11],
                 st, rs_nerr, d_deg, coherent ? 'C' : 'D', utc);
    return finish(buf, cap, n);
}

int eczas_diag_evt(char *buf, size_t cap, const char *text)
{
    int n;

    if (!buf || !text || cap < 8)
        return -1;
    n = snprintf(buf, cap, "EVT,%s", text);
    return finish(buf, cap, n);
}
