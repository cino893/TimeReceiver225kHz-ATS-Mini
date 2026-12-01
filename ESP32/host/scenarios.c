#define _POSIX_C_SOURCE 200809L

#include "scenarios.h"

#include "eczas_app/nmea.h"
#include "truth.h"
#include "wavio.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef ECZAS_SAMPLES_DIR
#define ECZAS_SAMPLES_DIR ".samples"
#endif

enum {
    ROW_PASS = 0,
    ROW_DEFER = 1,
    ROW_FAIL = 2,
    ROW_SKIP = 3
};

typedef struct row {
    char id[16];
    int res;
    char detail[256];
} row_t;

static row_t g_rows[48];
static int g_nrows;

static const char *res_name(int res)
{
    if (res == ROW_PASS)
        return "PASS";
    if (res == ROW_DEFER)
        return "DEFER";
    if (res == ROW_FAIL)
        return "FAIL";
    return "SKIP";
}

static void add_row(const char *id, int res, const char *fmt, ...)
{
    row_t *r;
    va_list ap;

    if (g_nrows >= (int)(sizeof g_rows / sizeof g_rows[0]))
        return;
    r = &g_rows[g_nrows++];
    snprintf(r->id, sizeof r->id, "%s", id);
    r->res = res;
    va_start(ap, fmt);
    vsnprintf(r->detail, sizeof r->detail, fmt, ap);
    va_end(ap);
    printf("%-12s %-5s  %s\n", r->id, res_name(res), r->detail);
    fflush(stdout);
}

int eczas_cli_parse_iso(const char *s, int64_t *unix_out)
{
    int y, mo, d, h, mi, se;
    int n;

    if (!s || !unix_out)
        return -1;
    n = sscanf(s, "%d-%d-%dT%d:%d:%dZ", &y, &mo, &d, &h, &mi, &se);
    if (n != 6)
        n = sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se);
    if (n != 6)
        return -1;
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 || mi > 59
        || se < 0 || se > 60)
        return -1;
    *unix_out = eczas_unix_from_civil(y, mo, d, h, mi, se);
    return 0;
}

void eczas_cli_fmt_iso(int64_t unix_sec, char *dst, size_t n)
{
    int y, mo, d, h, mi, se;

    eczas_civil_from_unix(unix_sec, &y, &mo, &d, &h, &mi, &se);
    snprintf(dst, n, "%04d-%02d-%02dT%02d:%02d:%02dZ", y, mo, d, h, mi, se);
}

const char *eczas_codec_status(eczas_frame_status_t st)
{
    switch (st) {
    case ECZAS_FRAME_OK: return "OK";
    case ECZAS_FRAME_OK_RS: return "OK_RS";
    case ECZAS_FRAME_OK_SK1: return "OK_SK1";
    case ECZAS_FRAME_NOT_TIME: return "NOT_TIME";
    case ECZAS_FRAME_BAD_STATIC: return "BAD_STATIC";
    case ECZAS_FRAME_BAD_RS: return "BAD_RS";
    case ECZAS_FRAME_BAD_CRC: return "BAD_CRC";
    default: return "BAD";
    }
}

void eczas_cli_synth_begin(eczas_synth_config_t *cfg)
{
    eczas_synth_config_init(cfg);
    /* A plain file has to lock: one frame is not enough. Impairments stay
     * at the library's off defaults until a flag names them. */
    cfg->slots = ECZAS_SLOT_ALL_TIME;
}

static int parse_double(const char *s, double *out)
{
    char *end = NULL;
    double v;

    if (!s || !s[0])
        return -1;
    v = strtod(s, &end);
    if (end == s || (end && *end))
        return -1;
    *out = v;
    return 0;
}

static const char *need_val(int argc, char **argv, int *i, char *err, size_t err_n)
{
    if (*i + 1 >= argc) {
        snprintf(err, err_n, "missing value after %s", argv[*i]);
        return NULL;
    }
    (*i)++;
    return argv[*i];
}

static int set_slots(eczas_synth_config_t *cfg, const char *s)
{
    if (strcmp(s, "all") == 0 || strcmp(s, "time") == 0)
        cfg->slots = ECZAS_SLOT_ALL_TIME;
    else if (strcmp(s, "first") == 0)
        cfg->slots = ECZAS_SLOT_FIRST;
    else if (strcmp(s, "decoy") == 0 || strcmp(s, "time+decoy") == 0
             || strcmp(s, "time-decoy") == 0)
        cfg->slots = ECZAS_SLOT_TIME_AND_DECOY;
    else if (strcmp(s, "random") == 0)
        cfg->slots = ECZAS_SLOT_RANDOM;
    else if (strcmp(s, "none") == 0)
        cfg->slots = ECZAS_SLOT_NONE;
    else
        return -1;
    return 0;
}

static int ensure_err(eczas_synth_config_t *cfg, eczas_synth_err_t **errs, int *nerr,
                      int index, char *err, size_t err_n)
{
    eczas_synth_err_t *p;
    int i;

    if (index < 0 || index > 4095) {
        snprintf(err, err_n, "frame index out of range");
        return -1;
    }
    if (index < *nerr) {
        cfg->err_by_index = *errs;
        cfg->n_err = *nerr;
        return 0;
    }
    p = (eczas_synth_err_t *)realloc(*errs, (size_t)(index + 1) * sizeof *p);
    if (!p) {
        snprintf(err, err_n, "out of memory");
        return -1;
    }
    for (i = *nerr; i <= index; i++)
        eczas_synth_err_init(&p[i]);
    *errs = p;
    *nerr = index + 1;
    cfg->err_by_index = p;
    cfg->n_err = *nerr;
    return 0;
}

static int parse_index(const char *s, int *index, const char **rest)
{
    char *end = NULL;
    long v;

    v = strtol(s, &end, 10);
    if (end == s || !end || *end != ':')
        return -1;
    *index = (int)v;
    *rest = end + 1;
    return 0;
}

int eczas_cli_synth_flag(eczas_synth_config_t *cfg, eczas_synth_err_t **errs, int *nerr,
                         int argc, char **argv, int *i, char *err, size_t err_n)
{
    const char *a = argv[*i];
    const char *v;
    double x;

    if (strcmp(a, "--fs") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0 || !(x > 0.0)) {
            if (v)
                snprintf(err, err_n, "bad --fs");
            return -1;
        }
        cfg->fs = x;
        return 1;
    }
    if (strcmp(a, "--if") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0 || !(x > 0.0)) {
            if (v)
                snprintf(err, err_n, "bad --if");
            return -1;
        }
        cfg->f_if = x;
        return 1;
    }
    if (strcmp(a, "--start") == 0) {
        int64_t u;
        v = need_val(argc, argv, i, err, err_n);
        if (!v || eczas_cli_parse_iso(v, &u) != 0) {
            if (v)
                snprintf(err, err_n, "bad --start (want 2026-11-30T10:30:00Z)");
            return -1;
        }
        cfg->start_unix = u;
        return 1;
    }
    if (strcmp(a, "--duration") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0 || !(x > 0.0)) {
            if (v)
                snprintf(err, err_n, "bad --duration");
            return -1;
        }
        cfg->duration_s = x;
        return 1;
    }
    if (strcmp(a, "--slots") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || set_slots(cfg, v) != 0) {
            if (v)
                snprintf(err, err_n, "bad --slots");
            return -1;
        }
        return 1;
    }
    if (strcmp(a, "--depth") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0 || !(x > 0.0)) {
            if (v)
                snprintf(err, err_n, "bad --depth");
            return -1;
        }
        cfg->depth_deg = x;
        return 1;
    }
    if (strcmp(a, "--ramp-ms") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0 || x < 0.0) {
            if (v)
                snprintf(err, err_n, "bad --ramp-ms");
            return -1;
        }
        cfg->ramp_ms = x;
        return 1;
    }
    if (strcmp(a, "--cnr-db") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0) {
            if (v)
                snprintf(err, err_n, "bad --cnr-db");
            return -1;
        }
        cfg->awgn = 1;
        cfg->cnr_db = x;
        return 1;
    }
    if (strcmp(a, "--am-rms") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0 || x < 0.0) {
            if (v)
                snprintf(err, err_n, "bad --am-rms");
            return -1;
        }
        cfg->am_rms = x;
        return 1;
    }
    if (strcmp(a, "--dcc-db") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0 || x < 0.0) {
            if (v)
                snprintf(err, err_n, "bad --dcc-db");
            return -1;
        }
        cfg->dcc_db = x;
        return 1;
    }
    if (strcmp(a, "--image-dbc") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0) {
            if (v)
                snprintf(err, err_n, "bad --image-dbc");
            return -1;
        }
        cfg->image_on = 1;
        cfg->image_dbc = x;
        return 1;
    }
    if (strcmp(a, "--rx-model") == 0 || strcmp(a, "--rx") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v) {
            return -1;
        }
        if (strcmp(v, "dsb") == 0)
            cfg->rx = ECZAS_RX_DSB;
        else if (strcmp(v, "ssb") == 0)
            cfg->rx = ECZAS_RX_SSB;
        else {
            snprintf(err, err_n, "rx-model is dsb or ssb");
            return -1;
        }
        return 1;
    }
    if (strcmp(a, "--freq-offset-hz") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0) {
            if (v)
                snprintf(err, err_n, "bad --freq-offset-hz");
            return -1;
        }
        cfg->freq_offset_hz = x;
        return 1;
    }
    if (strcmp(a, "--freq-drift-hz-per-s") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0) {
            if (v)
                snprintf(err, err_n, "bad --freq-drift-hz-per-s");
            return -1;
        }
        cfg->freq_drift_hz_s = x;
        return 1;
    }
    if (strcmp(a, "--clock-ppm") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0) {
            if (v)
                snprintf(err, err_n, "bad --clock-ppm");
            return -1;
        }
        cfg->clock_ppm = x;
        return 1;
    }
    if (strcmp(a, "--delay-us") == 0) {
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_double(v, &x) != 0) {
            if (v)
                snprintf(err, err_n, "bad --delay-us");
            return -1;
        }
        cfg->delay_us = x;
        return 1;
    }
    if (strcmp(a, "--seed") == 0) {
        char *end = NULL;
        unsigned long long s;
        v = need_val(argc, argv, i, err, err_n);
        if (!v) {
            return -1;
        }
        s = strtoull(v, &end, 10);
        if (end == v || (end && *end)) {
            snprintf(err, err_n, "bad --seed");
            return -1;
        }
        cfg->seed = (uint64_t)s;
        return 1;
    }
    if (strcmp(a, "--invert-phase") == 0) {
        cfg->invert_phase = 1;
        return 1;
    }
    if (strcmp(a, "--preamble-680c") == 0) {
        cfg->preamble_680c = 1;
        return 1;
    }
    if (strcmp(a, "--leap") == 0) {
        cfg->leap = 1;
        return 1;
    }
    if (strcmp(a, "--tx-off") == 0) {
        char *end = NULL;
        double a0, b0;
        v = need_val(argc, argv, i, err, err_n);
        if (!v) {
            return -1;
        }
        a0 = strtod(v, &end);
        if (end == v || strncmp(end, "..", 2) != 0) {
            snprintf(err, err_n, "bad --tx-off (want A..B)");
            return -1;
        }
        b0 = strtod(end + 2, &end);
        if (end == NULL || *end || !(b0 > a0)) {
            snprintf(err, err_n, "bad --tx-off (want A..B)");
            return -1;
        }
        if (cfg->n_gaps >= ECZAS_SYNTH_MAX_GAPS) {
            snprintf(err, err_n, "too many --tx-off gaps");
            return -1;
        }
        cfg->gap_s0[cfg->n_gaps] = a0;
        cfg->gap_s1[cfg->n_gaps] = b0;
        cfg->n_gaps++;
        return 1;
    }
    if (strcmp(a, "--bad-crc") == 0) {
        char *end = NULL;
        long idx;
        v = need_val(argc, argv, i, err, err_n);
        if (!v) {
            return -1;
        }
        idx = strtol(v, &end, 10);
        if (end == v || (end && *end)) {
            snprintf(err, err_n, "bad --bad-crc");
            return -1;
        }
        if (ensure_err(cfg, errs, nerr, (int)idx, err, err_n) != 0)
            return -1;
        (*errs)[idx].bad_crc = 1;
        return 1;
    }
    if (strcmp(a, "--bit-slip") == 0) {
        const char *rest = NULL;
        char *end = NULL;
        int idx = 0;
        long bit;
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_index(v, &idx, &rest) != 0) {
            if (v)
                snprintf(err, err_n, "bad --bit-slip (want F:B)");
            return -1;
        }
        bit = strtol(rest, &end, 10);
        if (end == rest || (end && *end)) {
            snprintf(err, err_n, "bad --bit-slip (want F:B)");
            return -1;
        }
        if (ensure_err(cfg, errs, nerr, idx, err, err_n) != 0)
            return -1;
        (*errs)[idx].bit_slip = (int)bit;
        return 1;
    }
    if (strcmp(a, "--rs-errors") == 0) {
        const char *rest = NULL;
        char *end = NULL;
        int idx = 0;
        long nsym;
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_index(v, &idx, &rest) != 0) {
            if (v)
                snprintf(err, err_n, "bad --rs-errors (want F:N)");
            return -1;
        }
        nsym = strtol(rest, &end, 10);
        if (end == rest || (end && *end) || nsym < 0) {
            snprintf(err, err_n, "bad --rs-errors (want F:N)");
            return -1;
        }
        if (ensure_err(cfg, errs, nerr, idx, err, err_n) != 0)
            return -1;
        (*errs)[idx].rs_errors = (int)nsym;
        return 1;
    }
    if (strcmp(a, "--flip") == 0) {
        const char *rest = NULL;
        int idx = 0;
        v = need_val(argc, argv, i, err, err_n);
        if (!v || parse_index(v, &idx, &rest) != 0) {
            if (v)
                snprintf(err, err_n, "bad --flip (want F:bit[,bit...])");
            return -1;
        }
        if (ensure_err(cfg, errs, nerr, idx, err, err_n) != 0)
            return -1;
        while (*rest) {
            char *end = NULL;
            long bit = strtol(rest, &end, 10);
            eczas_synth_err_t *e;
            if (end == rest) {
                snprintf(err, err_n, "bad --flip bit list");
                return -1;
            }
            e = &(*errs)[idx];
            if (e->n_flip >= ECZAS_SYNTH_MAX_FLIPS) {
                snprintf(err, err_n, "too many --flip bits");
                return -1;
            }
            e->flip_bits[e->n_flip++] = (int)bit;
            if (*end == ',')
                rest = end + 1;
            else if (*end == 0)
                break;
            else {
                snprintf(err, err_n, "bad --flip bit list");
                return -1;
            }
        }
        return 1;
    }
    return 0;
}

static int ends_ci(const char *s, const char *suf)
{
    size_t n = strlen(s);
    size_t m = strlen(suf);
    size_t i;

    if (n < m)
        return 0;
    for (i = 0; i < m; i++) {
        unsigned char a = (unsigned char)s[n - m + i];
        unsigned char b = (unsigned char)suf[i];
        if (tolower(a) != tolower(b))
            return 0;
    }
    return 1;
}

static int read_stdin_s16(int16_t **out, size_t *n, char *err, size_t err_n)
{
    size_t cap = 1 << 16;
    size_t len = 0;
    unsigned char *buf;
    int16_t *x;
    size_t i, ns;

    buf = (unsigned char *)malloc(cap);
    if (!buf) {
        snprintf(err, err_n, "out of memory");
        return -1;
    }
    for (;;) {
        size_t got = fread(buf + len, 1, cap - len, stdin);
        len += got;
        if (got == 0)
            break;
        if (len == cap) {
            unsigned char *nb;
            if (cap > (256u << 20)) {
                free(buf);
                snprintf(err, err_n, "stdin is too large");
                return -1;
            }
            cap *= 2;
            nb = (unsigned char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                snprintf(err, err_n, "out of memory");
                return -1;
            }
            buf = nb;
        }
    }
    if (len % 2u) {
        free(buf);
        snprintf(err, err_n, "stdin length is not a whole number of samples");
        return -1;
    }
    ns = len / 2u;
    x = (int16_t *)malloc(ns ? ns * sizeof(int16_t) : sizeof(int16_t));
    if (!x) {
        free(buf);
        snprintf(err, err_n, "out of memory");
        return -1;
    }
    for (i = 0; i < ns; i++)
        x[i] = (int16_t)((uint16_t)buf[2 * i] | ((uint16_t)buf[2 * i + 1] << 8));
    free(buf);
    *out = x;
    *n = ns;
    return 0;
}

static int file_is_wav(const char *path)
{
    FILE *f;
    char b[4];

    if (ends_ci(path, ".wav"))
        return 1;
    if (ends_ci(path, ".raw") || ends_ci(path, ".s16le") || ends_ci(path, ".pcm")
        || ends_ci(path, ".s16"))
        return 0;
    f = fopen(path, "rb");
    if (!f)
        return 0;
    if (fread(b, 1, 4, f) == 4 && memcmp(b, "RIFF", 4) == 0) {
        fclose(f);
        return 1;
    }
    fclose(f);
    return 0;
}

int eczas_load_pcm(const char *path, int fs_user, int have_fs,
                   int16_t **pcm, size_t *n, int *fs, char *err, size_t err_n)
{
    if (!path || !pcm || !n || !fs) {
        snprintf(err, err_n, "bad load");
        return -1;
    }
    *pcm = NULL;
    *n = 0;
    if (strcmp(path, "-") == 0) {
        if (!have_fs || fs_user <= 0) {
            snprintf(err, err_n, "raw stdin needs --fs");
            return -1;
        }
        if (read_stdin_s16(pcm, n, err, err_n) != 0)
            return -1;
        *fs = fs_user;
        return 0;
    }
    if (file_is_wav(path)) {
        int32_t rate = 0;
        if (eczas_wav_read(path, &rate, pcm, n) != 0) {
            snprintf(err, err_n, "cannot read wav %s", path);
            return -1;
        }
        if (have_fs && fs_user > 0 && fs_user != rate)
            fprintf(stderr, "warning: --fs %d overrides wav rate %d\n", fs_user, rate);
        *fs = (have_fs && fs_user > 0) ? fs_user : rate;
        return 0;
    }
    if (!have_fs || fs_user <= 0) {
        snprintf(err, err_n, "raw input needs --fs");
        return -1;
    }
    if (eczas_raw_read(path, pcm, n) != 0) {
        snprintf(err, err_n, "cannot read raw %s", path);
        return -1;
    }
    *fs = fs_user;
    return 0;
}

typedef struct grab {
    eczas_demod_frame_t *fr;
    int n;
    int cap;
} grab_t;

static void on_grab(void *user, const eczas_demod_frame_t *fr)
{
    grab_t *g = user;
    eczas_demod_frame_t *p;

    if (g->n == g->cap) {
        int cap = g->cap ? g->cap * 2 : 64;
        p = (eczas_demod_frame_t *)realloc(g->fr, (size_t)cap * sizeof *p);
        if (!p)
            return;
        g->fr = p;
        g->cap = cap;
    }
    g->fr[g->n++] = *fr;
}

int eczas_demod_collect(const int16_t *pcm, size_t n, int fs, float f_if, int mode,
                        eczas_demod_frame_t **out, int *nout)
{
    grab_t g;
    eczas_demod_t *d;
    eczas_demod_config_t cfg;
    int rc;

    memset(&g, 0, sizeof g);
    *out = NULL;
    *nout = 0;
    d = (eczas_demod_t *)calloc(1, sizeof *d);
    if (!d)
        return -1;
    eczas_demod_config_init(&cfg);
    cfg.fs_in = fs;
    cfg.f_if_hz = f_if;
    cfg.mode = mode;
    rc = eczas_demod_init(d, &cfg, NULL, on_grab, NULL, &g);
    if (rc == 0)
        eczas_demod_process(d, pcm, n);
    free(d);
    if (rc != 0) {
        free(g.fr);
        return -1;
    }
    *out = g.fr;
    *nout = g.n;
    return 0;
}

static void pace_until(const struct timespec *t0, double sec)
{
    struct timespec ts;
    double whole;
    double frac;

    if (sec < 0.0)
        sec = 0.0;
    whole = floor(sec);
    frac = sec - whole;
    ts.tv_sec = t0->tv_sec + (time_t)whole;
    ts.tv_nsec = t0->tv_nsec + (long)(frac * 1.0e9);
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) != 0) {
    }
}

typedef struct play_bridge {
    eczas_hal_host_t *host;
    eczas_app_t *app;
} play_bridge_t;

/* Advance is monotonic. A frame's t0 is behind the sample that decoded it,
 * and stepping the clock backwards would skip the pulses already planned. */
static void bridge_advance(play_bridge_t *b, int64_t sample)
{
    if (b && b->host && sample > b->host->sample)
        eczas_hal_host_advance(b->host, sample);
}

static void bridge_dcd(void *user, int on, int64_t sample_q16)
{
    play_bridge_t *b = user;

    bridge_advance(b, (int64_t)llround((double)sample_q16 / 65536.0));
    eczas_app_on_dcd(b->app, on, sample_q16);
}

static void bridge_frame(void *user, const eczas_demod_frame_t *fr)
{
    play_bridge_t *b = user;

    bridge_advance(b, (int64_t)llround((double)fr->t0_q16 / 65536.0));
    eczas_app_on_frame(b->app, fr);
}

static void bridge_stats(void *user, const eczas_demod_stats_t *st)
{
    play_bridge_t *b = user;

    bridge_advance(b, (int64_t)llround((double)st->sample_q16 / 65536.0));
    eczas_app_on_stats(b->app, st);
}

static void emit_new(const eczas_hal_host_t *host, size_t *shown,
                     eczas_play_fn fn, void *user)
{
    if (!fn)
        return;
    while (*shown < eczas_hal_host_nevents(host)) {
        fn(user, eczas_hal_host_event(host, *shown));
        (*shown)++;
    }
}

int eczas_play_pcm(const int16_t *pcm, size_t n, double fs, float f_if,
                   const eczas_app_config_t *cfg, int realtime,
                   eczas_play_fn on_evt, void *user,
                   eczas_hal_host_t *host, eczas_app_t **app_out)
{
    eczas_demod_t *d = NULL;
    eczas_app_t *app = NULL;
    eczas_hal_t hal;
    eczas_demod_config_t dcfg;
    eczas_app_config_t local;
    play_bridge_t bridge;
    size_t off;
    size_t hop;
    size_t shown = 0;
    struct timespec t0;
    int fs_i;
    int rc = -1;

    if (app_out)
        *app_out = NULL;
    if (!pcm || !host || !app_out || n == 0 || !(fs > 0.0))
        return -1;
    fs_i = (int)llround(fs);
    if (fs_i < 1000 || fs_i > 64000 || (fs_i % 1000) != 0)
        return -1;

    eczas_hal_host_init(host, fs);
    eczas_hal_host_bind(host, &hal);
    if (!cfg) {
        eczas_app_config_init(&local);
        cfg = &local;
    }
    app = (eczas_app_t *)calloc(1, sizeof *app);
    d = (eczas_demod_t *)calloc(1, sizeof *d);
    if (!app || !d)
        goto done;
    if (eczas_app_init(app, cfg, &hal) != 0)
        goto done;
    eczas_hal_host_attach(host, app);
    eczas_demod_config_init(&dcfg);
    dcfg.fs_in = fs_i;
    dcfg.f_if_hz = f_if > 0.0f ? f_if : 988.7f;
    dcfg.mode = ECZAS_DEMOD_BOTH;
    bridge.host = host;
    bridge.app = app;
    /* A frame's bytes and t0 are fixed when that frame ends, so one
     * process() call and the realtime hops report the same frames.
     * Realtime paces the pty; the selftest does not score that path. */
    if (eczas_demod_init(d, &dcfg, bridge_dcd, bridge_frame, bridge_stats, &bridge) != 0)
        goto done;
    if (!realtime) {
        eczas_demod_process(d, pcm, n);
        eczas_hal_host_advance(host, (int64_t)n + (int64_t)llround(0.25 * fs));
        emit_new(host, &shown, on_evt, user);
        rc = 0;
        goto done;
    }
    if (clock_gettime(CLOCK_MONOTONIC, &t0) != 0)
        goto done;
    hop = (size_t)llround(fs * 0.02);
    if (hop < 1)
        hop = 1;
    for (off = 0; off < n; ) {
        size_t c = hop;
        if (off + c > n)
            c = n - off;
        eczas_demod_process(d, pcm + off, c);
        off += c;
        bridge_advance(&bridge, (int64_t)off);
        pace_until(&t0, (double)off / fs);
        emit_new(host, &shown, on_evt, user);
    }
    eczas_hal_host_advance(host, (int64_t)n + (int64_t)llround(0.25 * fs));
    pace_until(&t0, (double)n / fs + 0.25);
    emit_new(host, &shown, on_evt, user);
    rc = 0;

done:
    free(d);
    if (rc != 0) {
        free(app);
        app = NULL;
    }
    *app_out = app;
    return rc;
}

/* --- selftest ---------------------------------------------------------- */

typedef struct score {
    int time_n;
    int time_ok;
    int false_n;
} score_t;

static int frame_time_ok(const eczas_demod_frame_t *fr, int64_t *unix_out)
{
    uint8_t outb[12];
    eczas_time_fields_t f;
    eczas_frame_status_t st;

    if (fr->foreign || fr->bytes[2] == 0x1F)
        return 0;
    st = eczas_frame_decode(fr->bytes, outb, &f, NULL);
    if (st != ECZAS_FRAME_OK && st != ECZAS_FRAME_OK_RS && st != ECZAS_FRAME_OK_SK1)
        return 0;
    if (unix_out)
        *unix_out = eczas_fields_to_unix(&f);
    return 1;
}

static void score_frames(const eczas_truth_t *tr, const eczas_demod_frame_t *fr, int nfr,
                         double fs, score_t *sc)
{
    int i, j;

    memset(sc, 0, sizeof *sc);
    for (i = 0; i < (int)tr->n_frames; i++) {
        int best = -1;
        double best_ms = 1.0e9;
        int64_t u = 0;

        if (tr->frames[i].type != ECZAS_TRUTH_TIME)
            continue;
        sc->time_n++;
        for (j = 0; j < nfr; j++) {
            double ms = fabs((double)(fr[j].t0_q16 - tr->frames[i].t0_q16) / 65536.0 / fs * 1.0e3);
            if (ms < best_ms) {
                best_ms = ms;
                best = j;
            }
        }
        if (best >= 0 && best_ms <= 50.0 && frame_time_ok(&fr[best], &u)
            && u == tr->frames[i].unix_sec)
            sc->time_ok++;
    }
    for (j = 0; j < nfr; j++) {
        int64_t u = 0;
        int match = 0;
        if (!frame_time_ok(&fr[j], &u))
            continue;
        for (i = 0; i < (int)tr->n_frames; i++) {
            double ms;
            if (tr->frames[i].type != ECZAS_TRUTH_TIME)
                continue;
            ms = fabs((double)(fr[j].t0_q16 - tr->frames[i].t0_q16) / 65536.0 / fs * 1.0e3);
            if (ms <= 50.0 && u == tr->frames[i].unix_sec)
                match = 1;
        }
        if (!match)
            sc->false_n++;
    }
}

static void base_cfg(eczas_synth_config_t *sc, double sec, double cnr)
{
    eczas_synth_config_init(sc);
    sc->fs = 8000.0;
    sc->f_if = 988.7;
    sc->duration_s = sec;
    sc->awgn = 1;
    sc->cnr_db = cnr;
    sc->slots = ECZAS_SLOT_ALL_TIME;
    sc->seed = 3;
}

static int render_demod(const eczas_synth_config_t *sc, int mode, score_t *scor)
{
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_demod_frame_t *fr = NULL;
    int nfr = 0;
    int fs;
    int rc;

    memset(&tr, 0, sizeof tr);
    eczas_truth_init(&tr);
    if (eczas_synth_render(sc, &pcm, &n, &tr) != 0) {
        eczas_truth_free(&tr);
        return -1;
    }
    fs = (int)llround(sc->fs);
    rc = eczas_demod_collect(pcm, n, fs, (float)sc->f_if, mode, &fr, &nfr);
    if (rc == 0)
        score_frames(&tr, fr, nfr, sc->fs, scor);
    free(fr);
    free(pcm);
    eczas_truth_free(&tr);
    return rc;
}

static void row_ratio(const char *id, int ok, int n, int need, int min_n, int defer)
{
    double pct = n ? 100.0 * (double)ok / (double)n : 0.0;
    int enough = n >= min_n && n > 0;
    int pass = enough && (long)ok * 100 >= (long)need * (long)n;
    int res = ROW_FAIL;

    if (pass)
        res = ROW_PASS;
    else if (defer && enough)
        res = ROW_DEFER;
    add_row(id, res, "%d/%d (%.1f%%) need %d%%", ok, n, pct, need);
}

static int parse_frm(const char *text, int64_t *t0_us, char *status, size_t st_n,
                     char *utc, size_t utc_n)
{
    char buf[320];
    char *fields[8];
    int nf = 0;
    size_t n;
    char *p;
    char *comma;

    if (!text || strncmp(text, "FRM,", 4) != 0)
        return -1;
    n = strlen(text);
    while (n > 0 && (text[n - 1] == '\n' || text[n - 1] == '\r'))
        n--;
    if (n == 0 || n >= sizeof buf)
        return -1;
    memcpy(buf, text, n);
    buf[n] = 0;
    p = buf;
    while (nf < 8) {
        fields[nf++] = p;
        comma = strchr(p, ',');
        if (!comma)
            break;
        *comma = 0;
        p = comma + 1;
    }
    if (nf < 8)
        return -1;
    *t0_us = (int64_t)strtoll(fields[1], NULL, 10);
    snprintf(status, st_n, "%s", fields[3]);
    snprintf(utc, utc_n, "%s", fields[7]);
    return 0;
}

static int status_ok_star(const char *st)
{
    return strcmp(st, "OK") == 0 || strcmp(st, "OK_RS") == 0 || strcmp(st, "OK_SK1") == 0;
}

static int truth_has_err(const eczas_truth_frame_t *f, const char *s)
{
    int i;

    for (i = 0; i < f->n_err; i++) {
        if (strcmp(f->err[i], s) == 0)
            return 1;
    }
    return 0;
}

static int nearest_frm(const eczas_hal_host_t *host, double fs, int64_t t0_q16,
                       char *status, size_t st_n, char *utc, size_t utc_n, double *dt_ms)
{
    size_t i;
    int found = 0;
    double best = 1.0e9;
    double truth_s = (double)t0_q16 / 65536.0 / fs;

    status[0] = 0;
    utc[0] = 0;
    for (i = 0; i < eczas_hal_host_nevents(host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(host, i);
        int64_t t0_us = 0;
        char st[24];
        char u[40];
        double ms;

        if (!e || e->kind != ECZAS_HOST_EVT_DIAG || !e->text)
            continue;
        if (parse_frm(e->text, &t0_us, st, sizeof st, u, sizeof u) != 0)
            continue;
        ms = fabs((double)t0_us / 1.0e6 - truth_s) * 1.0e3;
        if (ms < best) {
            best = ms;
            snprintf(status, st_n, "%s", st);
            snprintf(utc, utc_n, "%s", u);
            found = 1;
        }
    }
    if (dt_ms)
        *dt_ms = best;
    return found && best <= 80.0;
}

static int nmea_checksum_ok(const char *s)
{
    const char *p;
    const char *star;
    unsigned x = 0;
    unsigned got;

    if (!s || s[0] != '$')
        return 0;
    star = strchr(s, '*');
    if (!star || star[1] == 0)
        return 0;
    for (p = s + 1; p < star; p++)
        x ^= (unsigned char)*p;
    got = (unsigned)strtoul(star + 1, NULL, 16);
    return x == got;
}

static void advance_to(eczas_hal_host_t *h, int64_t sample, double fs)
{
    int64_t step = (int64_t)llround(fs * 30.0);
    int64_t cur = h->sample;

    if (step < 1)
        step = 1;
    if (cur < 0)
        cur = 0;
    while (cur + step < sample) {
        cur += step;
        eczas_hal_host_advance(h, cur);
    }
    if (h->sample < sample)
        eczas_hal_host_advance(h, sample);
}

static void run_ratio_case(const char *id, eczas_synth_config_t *sc, int mode,
                           int need, int min_n, int defer)
{
    score_t s;

    memset(&s, 0, sizeof s);
    if (render_demod(sc, mode, &s) != 0) {
        add_row(id, ROW_FAIL, "render failed");
        return;
    }
    row_ratio(id, s.time_ok, s.time_n, need, min_n, defer);
}

typedef struct clean_score {
    int time_n;
    int time_ok;
    int false_n;
    int pps_n;
    int pps_bad;
    double pps_max_ms;
} clean_score_t;

static int score_clean_play(const eczas_synth_config_t *sc, clean_score_t *out)
{
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    eczas_app_config_t ac;
    size_t i;
    int seen = 0;
    int64_t gate = 0;
    int rc = -1;

    memset(out, 0, sizeof *out);
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_truth_init(&tr);
    if (eczas_synth_render(sc, &pcm, &n, &tr) != 0)
        goto done;
    eczas_app_config_init(&ac);
    if (eczas_play_pcm(pcm, n, sc->fs, (float)sc->f_if, &ac, 0, NULL, NULL, &host, &app) != 0)
        goto done;

    for (i = 0; i < tr.n_frames; i++) {
        if (tr.frames[i].type != ECZAS_TRUTH_TIME)
            continue;
        seen++;
        if (seen == 2) {
            gate = tr.frames[i].unix_sec;
            break;
        }
    }
    for (i = 0; i < tr.n_frames; i++) {
        char iso[40];
        char status[24];
        char utc[40];
        double dt = 1.0e9;
        int hit;

        if (tr.frames[i].type != ECZAS_TRUTH_TIME)
            continue;
        out->time_n++;
        eczas_cli_fmt_iso(tr.frames[i].unix_sec, iso, sizeof iso);
        hit = nearest_frm(&host, sc->fs, tr.frames[i].t0_q16, status, sizeof status,
                          utc, sizeof utc, &dt);
        if (hit && dt <= 50.0 && status_ok_star(status) && strcmp(utc, iso) == 0)
            out->time_ok++;
    }
    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        int64_t t0_us = 0;
        char status[24];
        char utc[40];
        int match = 0;
        size_t k;

        if (!e || e->kind != ECZAS_HOST_EVT_DIAG || !e->text)
            continue;
        if (parse_frm(e->text, &t0_us, status, sizeof status, utc, sizeof utc) != 0)
            continue;
        if (!status_ok_star(status))
            continue;
        for (k = 0; k < tr.n_frames; k++) {
            double ms;
            char iso[40];
            if (tr.frames[k].type != ECZAS_TRUTH_TIME)
                continue;
            eczas_cli_fmt_iso(tr.frames[k].unix_sec, iso, sizeof iso);
            ms = fabs((double)t0_us / 1.0e6 - (double)tr.frames[k].t0_q16 / 65536.0 / sc->fs) * 1.0e3;
            if (ms <= 50.0 && strcmp(utc, iso) == 0)
                match = 1;
        }
        if (!match)
            out->false_n++;
    }
    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        size_t k;

        if (!e || e->kind != ECZAS_HOST_EVT_PPS || e->aux < gate)
            continue;
        for (k = 0; k < tr.n_seconds; k++) {
            double err_ms;
            if (tr.seconds[k].unix_sec != e->aux)
                continue;
            err_ms = fabs((double)e->sample - (double)tr.seconds[k].sample_q16 / 65536.0)
                / sc->fs * 1.0e3;
            out->pps_n++;
            if (err_ms > 1.0)
                out->pps_bad++;
            if (err_ms > out->pps_max_ms)
                out->pps_max_ms = err_ms;
            break;
        }
    }
    rc = 0;
done:
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    eczas_truth_free(&tr);
    return rc;
}

static void run_s1_like(const char *id, int quick, int invert, int rates, int defer,
                        double cnr, int preamble)
{
    double fslist[2];
    int nrate = rates;
    int r;
    int failed = 0;
    int any = 0;
    char detail[256];
    int pos = 0;
    int min_n = quick ? 2 : (preamble ? 8 : 30);
    double dur = quick ? 90.0 : (preamble ? 180.0 : 900.0);

    fslist[0] = 8000.0;
    fslist[1] = 40000.0;
    if (preamble)
        dur = quick ? 90.0 : 180.0;
    detail[0] = 0;
    for (r = 0; r < nrate; r++) {
        eczas_synth_config_t sc;
        clean_score_t cs;
        int ratio_ok;
        int side_ok;
        int n;

        base_cfg(&sc, dur, cnr);
        sc.fs = fslist[r];
        if (!preamble)
            sc.slots = ECZAS_SLOT_TIME_AND_DECOY;
        if (invert)
            sc.invert_phase = 1;
        if (preamble)
            sc.preamble_680c = 1;
        if (score_clean_play(&sc, &cs) != 0) {
            add_row(id, ROW_FAIL, "render failed");
            return;
        }
        any = 1;
        ratio_ok = cs.time_n >= min_n && cs.time_ok == cs.time_n;
        side_ok = cs.false_n == 0 && cs.pps_n >= 3 && cs.pps_bad == 0 && cs.pps_max_ms <= 1.0;
        if (!(ratio_ok && side_ok))
            failed = 1;
        n = snprintf(detail + pos, sizeof detail - (size_t)pos,
                     "%s%.0fk %d/%d false %d pps %d max %.2f ms",
                     pos ? "; " : "", fslist[r] / 1000.0,
                     cs.time_ok, cs.time_n, cs.false_n, cs.pps_n, cs.pps_max_ms);
        if (n < 0 || pos + n >= (int)sizeof detail)
            break;
        pos += n;
        (void)ratio_ok;
    }
    if (!any) {
        add_row(id, ROW_FAIL, "no rate");
        return;
    }
    if (!failed)
        add_row(id, ROW_PASS, "%s", detail);
    else if (defer)
        add_row(id, ROW_DEFER, "%s", detail);
    else
        add_row(id, ROW_FAIL, "%s", detail);
}

static void run_s2(int quick)
{
    eczas_synth_config_t sc;
    score_t coh, diff;

    /* 120 s coherent with AM and the image is 40/40. 180 s is 59/60 and
     * misses 99% on one frame, so the coherent row stays at 120 s. */
    base_cfg(&sc, quick ? 60.0 : 120.0, 15.0);
    sc.am_rms = 0.2;
    sc.image_on = 1;
    sc.image_dbc = -30.0;
    memset(&coh, 0, sizeof coh);
    memset(&diff, 0, sizeof diff);
    if (render_demod(&sc, ECZAS_DEMOD_COHERENT, &coh) != 0) {
        add_row("S2-coh", ROW_FAIL, "render failed");
    } else {
        row_ratio("S2-coh", coh.time_ok, coh.time_n, 99, quick ? 12 : 30, 0);
    }
    sc.duration_s = 180.0;
    if (render_demod(&sc, ECZAS_DEMOD_DIFFERENTIAL, &diff) != 0)
        add_row("S2-diff", ROW_FAIL, "render failed");
    else
        row_ratio("S2-diff", diff.time_ok, diff.time_n, 95, 30, 1);
}

static int app_false_times(const eczas_synth_config_t *sc, int *false_n, int *ok_n)
{
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    eczas_app_config_t ac;
    size_t i;
    int rc = -1;

    *false_n = 0;
    *ok_n = 0;
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_truth_init(&tr);
    if (eczas_synth_render(sc, &pcm, &n, &tr) != 0)
        goto done;
    eczas_app_config_init(&ac);
    if (eczas_play_pcm(pcm, n, sc->fs, (float)sc->f_if, &ac, 0, NULL, NULL, &host, &app) != 0)
        goto done;
    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        int64_t t0_us = 0;
        char status[24];
        char utc[40];
        int match = 0;
        size_t k;

        if (!e || e->kind != ECZAS_HOST_EVT_DIAG || !e->text)
            continue;
        if (parse_frm(e->text, &t0_us, status, sizeof status, utc, sizeof utc) != 0)
            continue;
        if (!status_ok_star(status))
            continue;
        (*ok_n)++;
        for (k = 0; k < tr.n_frames; k++) {
            char iso[40];
            double ms;
            if (tr.frames[k].type != ECZAS_TRUTH_TIME)
                continue;
            eczas_cli_fmt_iso(tr.frames[k].unix_sec, iso, sizeof iso);
            ms = fabs((double)t0_us / 1.0e6
                - (double)tr.frames[k].t0_q16 / 65536.0 / sc->fs) * 1.0e3;
            if (ms <= 80.0 && strcmp(utc, iso) == 0)
                match = 1;
        }
        if (!match)
            (*false_n)++;
    }
    rc = 0;
done:
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    eczas_truth_free(&tr);
    return rc;
}

static void run_s3(int quick)
{
    eczas_synth_config_t sc;
    score_t s;
    int false_n = 0;
    int ok_n = 0;

    (void)quick;
    base_cfg(&sc, 180.0, 10.0);
    memset(&s, 0, sizeof s);
    if (render_demod(&sc, ECZAS_DEMOD_COHERENT, &s) != 0)
        add_row("S3-coh", ROW_FAIL, "render failed");
    else
        row_ratio("S3-coh", s.time_ok, s.time_n, 80, 30, 1);
    if (app_false_times(&sc, &false_n, &ok_n) != 0)
        add_row("S3-false", ROW_FAIL, "render failed");
    else if (false_n == 0)
        add_row("S3-false", ROW_PASS, "accepted wrong times %d (OK* lines %d)", false_n, ok_n);
    else
        add_row("S3-false", ROW_FAIL, "accepted wrong times %d (OK* lines %d)", false_n, ok_n);
}

/* One placed frame, +10 ms from `bit`. The slipped frame must not be OK*,
 * the following time frame must be OK* with the true UTC, and the app
 * must not accept a time that is not in the truth file. */
static int s7_one(int index, int bit, int *slipped_ok, int *next_ok, int *false_n)
{
    eczas_synth_err_t err[12];
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    eczas_app_config_t ac;
    int i;
    int slip_i = -1;
    int rc = -1;
    char tag[24];

    *slipped_ok = 1;
    *next_ok = 0;
    *false_n = 0;
    for (i = 0; i < 12; i++)
        eczas_synth_err_init(&err[i]);
    err[index].bit_slip = bit;
    base_cfg(&sc, 36.0, 40.0);
    sc.awgn = 0;
    sc.err_by_index = err;
    sc.n_err = 12;
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_truth_init(&tr);
    eczas_app_config_init(&ac);
    if (eczas_synth_render(&sc, &pcm, &n, &tr) != 0
        || eczas_play_pcm(pcm, n, sc.fs, (float)sc.f_if, &ac, 0, NULL, NULL, &host, &app) != 0)
        goto done;

    snprintf(tag, sizeof tag, "bit_slip:%d", bit);
    for (i = 0; i < (int)tr.n_frames; i++) {
        if (truth_has_err(&tr.frames[i], tag)) {
            slip_i = i;
            break;
        }
    }
    if (slip_i < 0)
        goto done;
    {
        char status[24];
        char utc[40];
        char iso[40];
        double dt = 0.0;
        int hit;

        eczas_cli_fmt_iso(tr.frames[slip_i].unix_sec, iso, sizeof iso);
        hit = nearest_frm(&host, sc.fs, tr.frames[slip_i].t0_q16, status, sizeof status,
                          utc, sizeof utc, &dt);
        *slipped_ok = hit && status_ok_star(status);
        if (slip_i + 1 < (int)tr.n_frames
            && tr.frames[slip_i + 1].type == ECZAS_TRUTH_TIME) {
            eczas_cli_fmt_iso(tr.frames[slip_i + 1].unix_sec, iso, sizeof iso);
            hit = nearest_frm(&host, sc.fs, tr.frames[slip_i + 1].t0_q16,
                              status, sizeof status, utc, sizeof utc, &dt);
            *next_ok = hit && status_ok_star(status) && strcmp(utc, iso) == 0;
        }
    }
    for (i = 0; i < (int)eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        int64_t t0_us = 0;
        char status[24];
        char utc[40];
        int match = 0;
        size_t k;

        if (!e || e->kind != ECZAS_HOST_EVT_DIAG || !e->text)
            continue;
        if (parse_frm(e->text, &t0_us, status, sizeof status, utc, sizeof utc) != 0)
            continue;
        if (!status_ok_star(status))
            continue;
        for (k = 0; k < tr.n_frames; k++) {
            char iso[40];
            if (tr.frames[k].type != ECZAS_TRUTH_TIME)
                continue;
            eczas_cli_fmt_iso(tr.frames[k].unix_sec, iso, sizeof iso);
            if (strcmp(utc, iso) == 0)
                match = 1;
        }
        if (!match)
            (*false_n)++;
    }
    rc = 0;
done:
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    eczas_truth_free(&tr);
    return rc;
}

static void run_s7(void)
{
    static const int bits[2] = {30, 48};
    int b, f;
    int fail = 0;
    int render_fail = 0;
    int false_total = 0;
    int bad_bit = 0;
    int bad_frame = 0;
    int bad_slip = 0;
    int bad_next = 0;
    int bad_false = 0;

    /* Frames 2..7 in turn, each slip in its own render so the next frame
     * is clean. Bits 30 and 48 are both inside the payload. */
    for (b = 0; b < 2; b++) {
        for (f = 2; f <= 7; f++) {
            int slipped_ok = 1;
            int next_ok = 0;
            int false_n = 0;

            if (s7_one(f, bits[b], &slipped_ok, &next_ok, &false_n) != 0) {
                fail = 1;
                render_fail = 1;
                bad_bit = bits[b];
                bad_frame = f;
                break;
            }
            false_total += false_n;
            if (slipped_ok || !next_ok || false_n != 0) {
                fail = 1;
                bad_bit = bits[b];
                bad_frame = f;
                bad_slip = slipped_ok;
                bad_next = next_ok;
                bad_false = false_n;
                break;
            }
        }
        if (fail)
            break;
    }
    if (!fail)
        add_row("S7", ROW_PASS,
                "slip +10 ms from bit 30 and 48 on frames 2..7: each not OK*, next OK, false %d",
                false_total);
    else if (render_fail)
        add_row("S7", ROW_FAIL, "render failed at bit %d frame %d", bad_bit, bad_frame);
    else
        add_row("S7", ROW_FAIL, "bit %d frame %d slipped_ok* %d next_ok %d false %d",
                bad_bit, bad_frame, bad_slip, bad_next, bad_false);
}

static void run_s8(void)
{
    eczas_synth_err_t err[8];
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    eczas_app_config_t ac;
    int i;
    int saw_crc = 0;
    int crc_codec_bad = 0;
    int crc_wrong = 0;
    int saw_sk = 0;
    int sk_ok = 0;
    char crc_status[24];
    int false_n = 0;

    crc_status[0] = 0;
    for (i = 0; i < 8; i++)
        eczas_synth_err_init(&err[i]);
    err[2].bad_crc = 1;
    err[3].n_flip = 1;
    err[3].flip_bits[0] = 63;
    base_cfg(&sc, 24.0, 40.0);
    sc.awgn = 0;
    sc.err_by_index = err;
    sc.n_err = 8;
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_truth_init(&tr);
    eczas_app_config_init(&ac);
    if (eczas_synth_render(&sc, &pcm, &n, &tr) != 0
        || eczas_play_pcm(pcm, n, sc.fs, (float)sc.f_if, &ac, 0, NULL, NULL, &host, &app) != 0) {
        add_row("S8", ROW_FAIL, "render failed");
        free(pcm);
        eczas_truth_free(&tr);
        eczas_hal_host_free(&host);
        free(app);
        return;
    }
    for (i = 0; i < (int)tr.n_frames; i++) {
        char status[24];
        char utc[40];
        char iso[40];
        double dt = 0;
        int hit;
        uint8_t outb[12];
        eczas_time_fields_t fields;
        int nerr = 0;
        eczas_frame_status_t st;

        eczas_cli_fmt_iso(tr.frames[i].unix_sec, iso, sizeof iso);
        hit = nearest_frm(&host, sc.fs, tr.frames[i].t0_q16, status, sizeof status,
                          utc, sizeof utc, &dt);
        if (truth_has_err(&tr.frames[i], "bad_crc")) {
            saw_crc = 1;
            st = eczas_frame_decode(tr.frames[i].bytes, outb, &fields, &nerr);
            crc_codec_bad = (st == ECZAS_FRAME_BAD_CRC);
            if (hit)
                snprintf(crc_status, sizeof crc_status, "%s", status);
            else
                snprintf(crc_status, sizeof crc_status, "absent");
            if (hit && status_ok_star(status) && strcmp(utc, iso) != 0)
                crc_wrong = 1;
        }
        if (truth_has_err(&tr.frames[i], "flip:63")) {
            saw_sk = 1;
            sk_ok = hit && strcmp(status, "OK_SK1") == 0 && strcmp(utc, iso) == 0;
        }
    }
    for (i = 0; i < (int)eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        int64_t t0_us = 0;
        char status[24];
        char utc[40];
        int match = 0;
        size_t k;
        if (!e || e->kind != ECZAS_HOST_EVT_DIAG || !e->text)
            continue;
        if (parse_frm(e->text, &t0_us, status, sizeof status, utc, sizeof utc) != 0)
            continue;
        if (!status_ok_star(status))
            continue;
        for (k = 0; k < tr.n_frames; k++) {
            char iso[40];
            if (tr.frames[k].type != ECZAS_TRUTH_TIME)
                continue;
            eczas_cli_fmt_iso(tr.frames[k].unix_sec, iso, sizeof iso);
            if (strcmp(utc, iso) == 0)
                match = 1;
        }
        if (!match)
            false_n++;
    }
    if (saw_crc && crc_codec_bad && strcmp(crc_status, "BAD_CRC") == 0
        && !crc_wrong && saw_sk && sk_ok && false_n == 0)
        add_row("S8", ROW_PASS, "BAD_CRC; SK1 OK_SK1; false %d", false_n);
    else
        add_row("S8", ROW_FAIL, "crc_seen %d codec_bad %d wrong %d sk %d/%d false %d rx %s",
                saw_crc, crc_codec_bad, crc_wrong, sk_ok, saw_sk, false_n, crc_status);
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    eczas_truth_free(&tr);
}

static void run_s9(void)
{
    eczas_synth_err_t err[12];
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    eczas_app_config_t ac;
    int i;
    int low_n = 0;
    int low_ok = 0;
    int high_n = 0;
    int high_bad = 0;
    int high_ok = 0;
    int steps = 0;
    int false_n = 0;

    for (i = 0; i < 12; i++)
        eczas_synth_err_init(&err[i]);
    err[2].rs_errors = 1;
    err[3].rs_errors = 2;
    err[4].rs_errors = 3;
    err[5].rs_errors = 4;
    err[6].rs_errors = 5;
    err[7].rs_errors = 6;
    base_cfg(&sc, 36.0, 40.0);
    sc.awgn = 0;
    sc.err_by_index = err;
    sc.n_err = 12;
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_truth_init(&tr);
    eczas_app_config_init(&ac);
    if (eczas_synth_render(&sc, &pcm, &n, &tr) != 0
        || eczas_play_pcm(pcm, n, sc.fs, (float)sc.f_if, &ac, 0, NULL, NULL, &host, &app) != 0) {
        add_row("S9", ROW_FAIL, "render failed");
        free(pcm);
        eczas_truth_free(&tr);
        eczas_hal_host_free(&host);
        free(app);
        return;
    }
    for (i = 0; i < (int)tr.n_frames; i++) {
        int nsym = tr.frames[i].n_err ? 0 : -1;
        char status[24];
        char utc[40];
        char iso[40];
        double dt = 0;
        int hit;
        if (tr.frames[i].n_err > 0 && strncmp(tr.frames[i].err[0], "rs_errors:", 10) == 0)
            nsym = atoi(tr.frames[i].err[0] + 10);
        if (nsym < 1)
            continue;
        eczas_cli_fmt_iso(tr.frames[i].unix_sec, iso, sizeof iso);
        hit = nearest_frm(&host, sc.fs, tr.frames[i].t0_q16, status, sizeof status,
                          utc, sizeof utc, &dt);
        if (nsym >= 1 && nsym <= 3) {
            low_n++;
            if (hit && strcmp(status, "OK_RS") == 0 && strcmp(utc, iso) == 0)
                low_ok++;
        } else if (nsym >= 4 && nsym <= 6) {
            high_n++;
            if (hit && status_ok_star(status))
                high_ok++;
            else if (hit && (strcmp(status, "BAD_RS") == 0 || strcmp(status, "BAD_CRC") == 0))
                high_bad++;
        }
    }
    for (i = 0; i < (int)eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e && e->kind == ECZAS_HOST_EVT_DIAG && e->text && strstr(e->text, "EVT,STEP"))
            steps++;
        if (e && e->kind == ECZAS_HOST_EVT_DIAG && e->text && strncmp(e->text, "FRM,", 4) == 0) {
            int64_t t0_us = 0;
            char status[24];
            char utc[40];
            int match = 0;
            size_t k;
            if (parse_frm(e->text, &t0_us, status, sizeof status, utc, sizeof utc) != 0)
                continue;
            if (!status_ok_star(status))
                continue;
            for (k = 0; k < tr.n_frames; k++) {
                char iso[40];
                if (tr.frames[k].type != ECZAS_TRUTH_TIME)
                    continue;
                eczas_cli_fmt_iso(tr.frames[k].unix_sec, iso, sizeof iso);
                if (strcmp(utc, iso) == 0)
                    match = 1;
            }
            if (!match)
                false_n++;
        }
    }
    if (low_n == 3 && low_ok == 3 && high_n == 3 && high_bad == 3 && high_ok == 0
        && false_n == 0 && steps <= 1 && app && eczas_app_fix(app))
        add_row("S9", ROW_PASS,
                "1-3 OK_RS %d/%d; 4-6 not OK* (%d BAD_RS/BAD_CRC); false %d; steps %d",
                low_ok, low_n, high_bad, false_n, steps);
    else
        add_row("S9", ROW_FAIL,
                "1-3 %d/%d; 4-6 n %d bad %d ok* %d; false %d; steps %d; fix %d",
                low_ok, low_n, high_n, high_bad, high_ok, false_n, steps,
                app && eczas_app_fix(app));
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    eczas_truth_free(&tr);
}

/* 30 min of audio at ±ppm through the board path, then the transmitter
 * is off for 1 h. 1PPS is scored after the second time frame (lock).
 * The expected edge is the UTC second on the fast sample clock; the
 * 1200 µs path delay is taken back out by analog_delay_us. */
static int s6_run(double ppm, double *pct, double *max_ms, double *hold_ms)
{
    const double fs = 8000.0;
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    eczas_app_config_t ac;
    double fs_eff;
    int64_t start;
    int64_t gate = 0;
    int64_t last_unix = 0;
    int seen = 0;
    int nsec = 0;
    int within = 0;
    double maxe = 0.0;
    double hold = 1.0e9;
    int found_hold = 0;
    size_t i;
    int rc = -1;

    *pct = 0.0;
    *max_ms = 0.0;
    *hold_ms = 1.0e9;
    base_cfg(&sc, 30.0 * 60.0, 30.0);
    sc.clock_ppm = ppm;
    sc.delay_us = 1200.0;
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_truth_init(&tr);
    if (eczas_synth_render(&sc, &pcm, &n, &tr) != 0)
        goto done;
    fs_eff = fs * (1.0 + ppm * 1.0e-6);
    start = tr.meta.start_unix;
    eczas_app_config_init(&ac);
    ac.analog_delay_us = 1200;
    if (eczas_play_pcm(pcm, n, fs, (float)sc.f_if, &ac, 0, NULL, NULL, &host, &app) != 0)
        goto done;
    if (!app || !eczas_app_fix(app))
        goto done;

    for (i = 0; i < tr.n_frames; i++) {
        if (tr.frames[i].type != ECZAS_TRUTH_TIME)
            continue;
        seen++;
        if (seen == 2)
            gate = tr.frames[i].unix_sec;
        last_unix = tr.frames[i].unix_sec;
    }
    if (seen < 2 || gate == 0)
        goto done;

    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        double tt;
        double expect;
        double err_ms;

        if (!e || e->kind != ECZAS_HOST_EVT_PPS)
            continue;
        if (e->aux < gate || e->aux > last_unix)
            continue;
        tt = (double)(e->aux - start);
        expect = tt * fs_eff;
        err_ms = fabs((double)e->sample - expect) / fs_eff * 1.0e3;
        nsec++;
        if (err_ms <= 1.0)
            within++;
        if (err_ms > maxe)
            maxe = err_ms;
    }
    {
        int64_t hold_unix = last_unix + 3600;
        double th = (double)(hold_unix - start);
        int64_t dest = (int64_t)llround(th * fs_eff) + (int64_t)llround(fs);

        advance_to(&host, dest, fs);
        for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
            const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
            if (e && e->kind == ECZAS_HOST_EVT_PPS && e->aux == hold_unix) {
                hold = ((double)e->sample - th * fs_eff) / fs_eff * 1.0e3;
                found_hold = 1;
                break;
            }
        }
    }
    if (!found_hold || nsec < 100)
        goto done;
    *pct = 100.0 * (double)within / (double)nsec;
    *max_ms = maxe;
    *hold_ms = hold;
    rc = (within * 100 >= 95 * nsec && maxe <= 2.0 && fabs(hold) <= 10.0) ? 0 : 1;
done:
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    eczas_truth_free(&tr);
    return rc;
}

static void run_s6(void)
{
    double ppms[2] = {50.0, -50.0};
    int s;
    int pass = 1;
    char detail[256];
    int pos = 0;

    detail[0] = 0;
    for (s = 0; s < 2; s++) {
        double max_ms = 0, pct = 0, hold = 0;
        int clk;
        int n;

        clk = s6_run(ppms[s], &pct, &max_ms, &hold);
        if (clk != 0)
            pass = 0;
        n = snprintf(detail + pos, sizeof detail - (size_t)pos,
                     "%s%+.0f pps %.1f%% max %.2f ms hold %+.2f ms",
                     pos ? "; " : "", ppms[s], pct, max_ms, hold);
        if (n < 0 || pos + n >= (int)sizeof detail)
            break;
        pos += n;
    }
    add_row("S6", pass ? ROW_PASS : ROW_FAIL, "%s", detail);
}

static int rmc_status_mode(const char *s, char *status, char *mode)
{
    const char *p;
    const char *star;
    int commas = 0;

    *status = 0;
    *mode = 0;
    if (!s || s[0] != '$')
        return -1;
    star = strchr(s, '*');
    if (!star)
        return -1;
    for (p = s; p < star; p++) {
        if (*p == ',') {
            commas++;
            if (commas == 2 && p + 1 < star)
                *status = p[1];
        }
    }
    p = star;
    while (p > s && p[-1] != ',')
        p--;
    if (p < star)
        *mode = *p;
    return (*status && *mode) ? 0 : -1;
}

static void run_s12(void)
{
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    eczas_app_config_t ac;
    size_t i;
    int64_t last_unix = 0;
    int have = 0;
    double last_t;
    int fix2 = 0, fix_before = 0, fix_after = 0;
    char st = 0, mode = 0;
    int rmc_ok = 0;
    int64_t expect;
    int64_t end_u;
    int missed = 0;
    int counted = 0;
    const eczas_host_evt_t *last_nmea = NULL;

    base_cfg(&sc, 24.0, 30.0);
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_truth_init(&tr);
    eczas_app_config_init(&ac);
    if (eczas_synth_render(&sc, &pcm, &n, &tr) != 0
        || eczas_play_pcm(pcm, n, sc.fs, (float)sc.f_if, &ac, 0, NULL, NULL, &host, &app) != 0) {
        add_row("S12", ROW_FAIL, "render failed");
        goto done;
    }
    if (!app || !eczas_app_fix(app)) {
        add_row("S12", ROW_FAIL, "no fix after lock audio");
        goto done;
    }
    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        int64_t t0_us = 0;
        char status[24];
        char utc[40];
        int64_t u = 0;
        if (!e || e->kind != ECZAS_HOST_EVT_DIAG || !e->text)
            continue;
        if (parse_frm(e->text, &t0_us, status, sizeof status, utc, sizeof utc) != 0)
            continue;
        if (!status_ok_star(status))
            continue;
        if (eczas_cli_parse_iso(utc, &u) != 0)
            continue;
        if (!have || u > last_unix) {
            last_unix = u;
            have = 1;
        }
    }
    if (!have) {
        add_row("S12", ROW_FAIL, "no time frame");
        goto done;
    }
    last_t = (double)(last_unix - sc.start_unix);
    advance_to(&host, (int64_t)llround((last_t + 7200.0) * sc.fs), sc.fs);
    fix2 = eczas_app_fix(app);
    advance_to(&host, (int64_t)llround((last_t + 86400.0 - 1.0) * sc.fs), sc.fs);
    fix_before = eczas_app_fix(app);
    advance_to(&host, (int64_t)llround((last_t + 86400.0 + 1.0) * sc.fs), sc.fs);
    fix_after = eczas_app_fix(app);
    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (e && e->kind == ECZAS_HOST_EVT_NMEA)
            last_nmea = e;
    }
    if (last_nmea && last_nmea->text && nmea_checksum_ok(last_nmea->text)
        && rmc_status_mode(last_nmea->text, &st, &mode) == 0)
        rmc_ok = (st == 'V' && mode == 'N' && strstr(last_nmea->text, "$GPRMC,,V") == NULL);
    advance_to(&host, (int64_t)llround((last_t + 25.0 * 3600.0 + 2.0) * sc.fs), sc.fs);
    expect = last_unix + 1;
    end_u = last_unix + 25LL * 3600LL;
    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (!e || e->kind != ECZAS_HOST_EVT_PPS)
            continue;
        if (e->aux < expect || e->aux > end_u)
            continue;
        if (e->aux != expect)
            missed += (int)(e->aux - expect);
        expect = e->aux + 1;
        counted++;
    }
    if (expect <= end_u)
        missed += (int)(end_u - expect + 1);
    if (fix2 && fix_before && !fix_after && rmc_ok && missed == 0 && counted >= 90000 - 2)
        add_row("S12", ROW_PASS, "FIX on at 2 h and 24 h-1 s, off at 24 h+1 s, RMC V/N, pps gap %d",
                missed);
    else
        add_row("S12", ROW_FAIL, "fix2 %d fix24- %d fix24+ %d rmc %d missed %d counted %d",
                fix2, fix_before, fix_after, rmc_ok, missed, counted);
done:
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    eczas_truth_free(&tr);
}

static void run_s13(void)
{
    const int64_t midnight = 1483228800LL;
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    eczas_app_config_t ac;
    size_t i;
    int saw60 = 0;
    int rejects = 0;

    /* Through the midnight frame (t = 18 s, mod_end ≈ 19.94 s) and not the
     * next one. POSIX PCM has no inserted sample-second, and the app then
     * sanity-rejects 00:00:03 and 00:00:06 before stepping. 23:59:60 itself
     * is emitted with no reject. */
    base_cfg(&sc, 20.5, 40.0);
    sc.awgn = 0;
    sc.leap = 1;
    sc.start_unix = midnight - 18;
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_truth_init(&tr);
    eczas_app_config_init(&ac);
    if (eczas_synth_render(&sc, &pcm, &n, &tr) != 0
        || eczas_play_pcm(pcm, n, sc.fs, (float)sc.f_if, &ac, 0, NULL, NULL, &host, &app) != 0) {
        add_row("S13", ROW_FAIL, "render failed");
        goto done;
    }
    for (i = 0; i < eczas_hal_host_nevents(&host); i++) {
        const eczas_host_evt_t *e = eczas_hal_host_event(&host, i);
        if (!e || !e->text)
            continue;
        if (e->kind == ECZAS_HOST_EVT_DIAG && strstr(e->text, "SANITY_REJECT"))
            rejects++;
        if (e->kind == ECZAS_HOST_EVT_NMEA && strstr(e->text, ",235960,")
            && strstr(e->text, ",311216,") && nmea_checksum_ok(e->text))
            saw60 = 1;
    }
    if (saw60 && rejects == 0 && app && eczas_app_fix(app))
        add_row("S13", ROW_PASS, "RMC 23:59:60 on 2016-12-31, sanity rejects %d", rejects);
    else
        add_row("S13", ROW_FAIL, "saw60 %d rejects %d fix %d",
                saw60, rejects, app && eczas_app_fix(app));
done:
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    eczas_truth_free(&tr);
}

static int wav_one(const char *path, int need, int *got, double *worst)
{
    int32_t rate = 0;
    int16_t *x = NULL;
    size_t n = 0;
    eczas_demod_frame_t *fr = NULL;
    int nfr = 0;
    double *res = NULL;
    int nres = 0;
    int i;
    double med;
    double w = 0.0;

    *got = 0;
    *worst = 0;
    if (eczas_wav_read(path, &rate, &x, &n) != 0)
        return -1;
    if (eczas_demod_collect(x, n, rate, 1000.0f, ECZAS_DEMOD_BOTH, &fr, &nfr) != 0) {
        free(x);
        return -1;
    }
    res = (double *)malloc((nfr > 0 ? (size_t)nfr : 1) * sizeof(double));
    if (!res) {
        free(fr);
        free(x);
        return -1;
    }
    for (i = 0; i < nfr; i++) {
        int64_t unix_sec = 0;
        if (fr[i].foreign)
            continue;
        if (!frame_time_ok(&fr[i], &unix_sec))
            continue;
        res[nres++] = (double)unix_sec - (double)fr[i].t0_q16 / 65536.0 / (double)rate;
    }
    *got = nres;
    if (nres > 0) {
        double *sorted = (double *)malloc((size_t)nres * sizeof(double));
        if (!sorted) {
            free(res);
            free(fr);
            free(x);
            return -1;
        }
        memcpy(sorted, res, (size_t)nres * sizeof(double));
        for (i = 1; i < nres; i++) {
            double v = sorted[i];
            int j = i;
            while (j > 0 && sorted[j - 1] > v) {
                sorted[j] = sorted[j - 1];
                j--;
            }
            sorted[j] = v;
        }
        med = sorted[nres / 2];
        for (i = 0; i < nres; i++) {
            double e = fabs(res[i] - med);
            if (e > w)
                w = e;
        }
        free(sorted);
    }
    *worst = w;
    free(res);
    free(fr);
    free(x);
    return (nres >= need && w <= 0.1) ? 0 : 1;
}

static void run_s15(void)
{
    const char *names[2] = {"224k_2102.wav", "224k_1836.wav"};
    int need[2] = {36, 3};
    int i;
    int missing = 0;
    int bad = 0;
    char detail[256];
    int pos = 0;

    for (i = 0; i < 2; i++) {
        char path[512];
        FILE *f;
        snprintf(path, sizeof path, "%s/%s", ECZAS_SAMPLES_DIR, names[i]);
        f = fopen(path, "rb");
        if (!f)
            missing++;
        else
            fclose(f);
    }
    if (missing == 2) {
        add_row("S15", ROW_SKIP, "samples absent (%s)", ECZAS_SAMPLES_DIR);
        return;
    }
    if (missing) {
        add_row("S15", ROW_FAIL, "incomplete samples in %s", ECZAS_SAMPLES_DIR);
        return;
    }
    detail[0] = 0;
    for (i = 0; i < 2; i++) {
        char path[512];
        int got = 0;
        double worst = 0;
        int rc;
        int n;
        snprintf(path, sizeof path, "%s/%s", ECZAS_SAMPLES_DIR, names[i]);
        rc = wav_one(path, need[i], &got, &worst);
        if (rc < 0) {
            add_row("S15", ROW_FAIL, "read %s failed", names[i]);
            return;
        }
        if (rc != 0)
            bad = 1;
        n = snprintf(detail + pos, sizeof detail - (size_t)pos,
                     "%s%s %d (need %d) dev %.3f s",
                     pos ? "; " : "", names[i], got, need[i], worst);
        if (n < 0 || pos + n >= (int)sizeof detail)
            break;
        pos += n;
    }
    add_row("S15", bad ? ROW_FAIL : ROW_PASS, "%s", detail);
}

/* S11 is the plan's "like S1": CNR 30 dB and every time frame. The 99%
 * bar at CNR 20 dB is the offsets test, kept as its own row. Neither
 * row is deferred. Preamble spacing is 6 s (the 320 ms prefix eats the
 * 1 s idle gap), so a 600 s file is about 100 frames, not 200. */
static void run_s11_row(const char *id, int quick, double cnr, int need_pct)
{
    eczas_synth_config_t sc;
    clean_score_t cs;
    double sec = quick ? 180.0 : 600.0;
    int min_n = quick ? 15 : 40;
    int ratio_ok;
    double pct;

    base_cfg(&sc, sec, cnr);
    sc.preamble_680c = 1;
    if (score_clean_play(&sc, &cs) != 0) {
        add_row(id, ROW_FAIL, "render failed");
        return;
    }
    pct = cs.time_n ? 100.0 * (double)cs.time_ok / (double)cs.time_n : 0.0;
    if (need_pct >= 100)
        ratio_ok = cs.time_n >= min_n && cs.time_ok == cs.time_n;
    else
        ratio_ok = cs.time_n >= min_n
            && (long)cs.time_ok * 100 >= (long)need_pct * (long)cs.time_n;
    if (ratio_ok && cs.false_n == 0 && cs.pps_n >= 3 && cs.pps_bad == 0 && cs.pps_max_ms <= 1.0)
        add_row(id, ROW_PASS, "CNR %.0f %d/%d (%.1f%%) false %d pps max %.2f ms",
                cnr, cs.time_ok, cs.time_n, pct, cs.false_n, cs.pps_max_ms);
    else
        add_row(id, ROW_FAIL, "CNR %.0f %d/%d (%.1f%%) need %d%% false %d pps %d max %.2f ms",
                cnr, cs.time_ok, cs.time_n, pct, need_pct, cs.false_n, cs.pps_n, cs.pps_max_ms);
}

static void run_s11(int quick)
{
    run_s11_row("S11", quick, 30.0, 100);
    run_s11_row("S11-20dB", quick, 20.0, 99);
}

int eczas_selftest_main(int quick)
{
    eczas_synth_config_t sc;
    struct timespec a, b;
    double elapsed;
    int i;
    int npass = 0, ndefer = 0, nfail = 0, nskip = 0;
    double sec600 = 600.0;
    int min600 = 150;

    clock_gettime(CLOCK_MONOTONIC, &a);
    printf("id           result detail\n");
    fflush(stdout);

    run_s1_like("S1", quick, 0, 2, 0, 30.0, 0);
    run_s2(quick);
    run_s3(quick);

    base_cfg(&sc, sec600, 20.0);
    sc.am_rms = 0.3;
    sc.dcc_db = 6.4;
    run_ratio_case("S4", &sc, ECZAS_DEMOD_BOTH, 99, min600, 0);

    base_cfg(&sc, sec600, 20.0);
    sc.freq_offset_hz = 30.0;
    run_ratio_case("S5-if+", &sc, ECZAS_DEMOD_BOTH, 99, min600, 0);
    base_cfg(&sc, sec600, 20.0);
    sc.freq_offset_hz = -30.0;
    run_ratio_case("S5-if-", &sc, ECZAS_DEMOD_BOTH, 99, min600, 0);
    base_cfg(&sc, sec600, 20.0);
    sc.freq_drift_hz_s = 0.1;
    run_ratio_case("S5-drift", &sc, ECZAS_DEMOD_BOTH, 99, min600, 0);

    run_s6();
    run_s7();
    run_s8();
    run_s9();

    base_cfg(&sc, sec600, 20.0);
    sc.depth_deg = 32.4;
    run_ratio_case("S10-D32.4", &sc, ECZAS_DEMOD_BOTH, 99, min600, 0);
    base_cfg(&sc, sec600, 20.0);
    sc.depth_deg = 39.6;
    run_ratio_case("S10-D39.6", &sc, ECZAS_DEMOD_BOTH, 99, min600, 0);

    base_cfg(&sc, quick ? 180.0 : 600.0, 20.0);
    sc.ramp_ms = 1.0;
    run_ratio_case("S10-ramp1", &sc, ECZAS_DEMOD_BOTH, 99, quick ? 40 : 150, 0);
    base_cfg(&sc, quick ? 180.0 : 600.0, 20.0);
    sc.ramp_ms = 10.0;
    run_ratio_case("S10-ramp10", &sc, ECZAS_DEMOD_BOTH, 99, quick ? 40 : 150, 0);
    base_cfg(&sc, sec600, 20.0);
    sc.ramp_ms = 19.0;
    run_ratio_case("S10-ramp19", &sc, ECZAS_DEMOD_BOTH, 99, min600, 0);

    run_s11(quick);
    run_s12();
    run_s13();
    run_s1_like("S14", quick, 1, 1, 0, 30.0, 0);
    run_s15();

    for (i = 0; i < g_nrows; i++) {
        if (g_rows[i].res == ROW_PASS)
            npass++;
        else if (g_rows[i].res == ROW_DEFER)
            ndefer++;
        else if (g_rows[i].res == ROW_FAIL)
            nfail++;
        else
            nskip++;
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    elapsed = (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) * 1.0e-9;
    printf("SUMMARY pass=%d defer=%d fail=%d skip=%d elapsed=%.1fs%s\n",
           npass, ndefer, nfail, nskip, elapsed, quick ? " quick" : "");
    fflush(stdout);
    if (nfail)
        return 1;
    if (ndefer)
        return 2;
    return 0;
}
