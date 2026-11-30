#include "truth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void eczas_truth_init(eczas_truth_t *t)
{
    memset(t, 0, sizeof *t);
}

void eczas_truth_free(eczas_truth_t *t)
{
    if (!t)
        return;
    free(t->frames);
    free(t->seconds);
    free(t->gaps);
    memset(t, 0, sizeof *t);
}

static void fmt_utc(int64_t unix_sec, char *dst, size_t n)
{
    time_t tt = (time_t)unix_sec;
    struct tm tm;
    struct tm *p = gmtime(&tt);

    if (!p) {
        snprintf(dst, n, "invalid");
        return;
    }
    tm = *p;
    snprintf(dst, n, "%04d-%02d-%02dT%02d:%02d:%02dZ",
        tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
        tm.tm_hour, tm.tm_min, tm.tm_sec);
}

static void fmt_bytes(const uint8_t b[12], char *dst)
{
    int i;

    for (i = 0; i < 12; i++)
        sprintf(dst + 2 * i, "%02x", b[i]);
    dst[24] = 0;
}

int eczas_truth_write(const eczas_truth_t *t, const char *path)
{
    FILE *f;
    size_t i;
    char utc[80];
    char hex[25];
    const eczas_truth_meta_t *m;

    if (!t || !path)
        return -1;
    f = fopen(path, "w");
    if (!f)
        return -1;

    m = &t->meta;
    if (fprintf(f,
            "{\"kind\":\"meta\",\"fs\":%.8g,\"f_if\":%.8g,"
            "\"start_unix\":%lld,\"duration_s\":%.8g,\"seed\":%llu,"
            "\"clock_ppm\":%.8g,\"delay_us\":%.8g,\"depth_deg\":%.8g,"
            "\"ramp_ms\":%.8g,\"invert_phase\":%d,\"rx\":\"%s\"}\n",
            m->fs, m->f_if,
            (long long)m->start_unix, m->duration_s,
            (unsigned long long)m->seed,
            m->clock_ppm, m->delay_us, m->depth_deg, m->ramp_ms,
            m->invert_phase ? 1 : 0,
            m->rx_ssb ? "ssb" : "dsb") < 0)
        goto fail;

    for (i = 0; i < t->n_seconds; i++) {
        fmt_utc(t->seconds[i].unix_sec, utc, sizeof utc);
        if (fprintf(f,
                "{\"kind\":\"second\",\"unix\":%lld,\"utc\":\"%s\","
                "\"sample_q16\":%lld}\n",
                (long long)t->seconds[i].unix_sec, utc,
                (long long)t->seconds[i].sample_q16) < 0)
            goto fail;
    }

    for (i = 0; i < t->n_frames; i++) {
        const eczas_truth_frame_t *fr = &t->frames[i];
        int e;

        fmt_utc(fr->unix_sec, utc, sizeof utc);
        fmt_bytes(fr->bytes, hex);
        if (fprintf(f,
                "{\"kind\":\"frame\",\"unix\":%lld,\"utc\":\"%s\","
                "\"t0_q16\":%lld,\"type\":\"%s\",\"bytes\":\"%s\","
                "\"preamble_680c\":%d,\"leap\":%d,\"errors\":[",
                (long long)fr->unix_sec, utc,
                (long long)fr->t0_q16,
                fr->type == ECZAS_TRUTH_DECOY ? "decoy" : "time",
                hex,
                fr->preamble_680c ? 1 : 0,
                fr->leap ? 1 : 0) < 0)
            goto fail;
        for (e = 0; e < fr->n_err; e++) {
            if (fprintf(f, "%s\"%s\"", e ? "," : "", fr->err[e]) < 0)
                goto fail;
        }
        if (fprintf(f, "]}\n") < 0)
            goto fail;
    }

    for (i = 0; i < t->n_gaps; i++) {
        const eczas_truth_gap_t *g = &t->gaps[i];

        if (fprintf(f,
                "{\"kind\":\"gap\",\"start_s\":%.8g,\"end_s\":%.8g,"
                "\"start_q16\":%lld,\"end_q16\":%lld}\n",
                g->start_s, g->end_s,
                (long long)g->start_q16, (long long)g->end_q16) < 0)
            goto fail;
    }

    if (fclose(f) != 0)
        return -1;
    return 0;
fail:
    fclose(f);
    return -1;
}
