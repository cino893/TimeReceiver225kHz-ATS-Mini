#ifndef TEST_DEMOD_UTIL_H
#define TEST_DEMOD_UTIL_H

#include "check.h"
#include "synth.h"
#include "wavio.h"

#include "eczas/demod.h"
#include "eczas/frame.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__)
#define DEMOD_UNUSED __attribute__((unused))
#else
#define DEMOD_UNUSED
#endif

typedef struct demod_grab {
    eczas_demod_frame_t *fr;
    int n;
    int cap;
    int stats;
} demod_grab_t;

static void DEMOD_UNUSED demod_on_frame(void *user, const eczas_demod_frame_t *fr)
{
    demod_grab_t *g = user;

    if (g->n < g->cap)
        g->fr[g->n++] = *fr;
}

static void DEMOD_UNUSED demod_on_stats(void *user, const eczas_demod_stats_t *st)
{
    (void)st;
    ((demod_grab_t *)user)->stats++;
}

static int DEMOD_UNUSED demod_grab_init(demod_grab_t *g, int cap)
{
    memset(g, 0, sizeof *g);
    g->fr = calloc((size_t)cap, sizeof *g->fr);
    g->cap = cap;
    return g->fr ? 0 : -1;
}

static void DEMOD_UNUSED demod_grab_free(demod_grab_t *g)
{
    free(g->fr);
    g->fr = NULL;
}

/* Render, demodulate, and keep every callback. lpf_hz 0 selects the default. */
static int DEMOD_UNUSED demod_run(const eczas_synth_config_t *sc, int mode, float lpf_hz,
                     demod_grab_t *g, eczas_truth_t *tr)
{
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_demod_t *d;
    eczas_demod_config_t cfg;
    int rc;

    eczas_truth_init(tr);
    if (eczas_synth_render(sc, &pcm, &n, tr) != 0)
        return -1;
    d = calloc(1, sizeof *d);
    if (!d) {
        free(pcm);
        return -1;
    }
    eczas_demod_config_init(&cfg);
    cfg.fs_in = (int)(sc->fs + 0.5);
    cfg.f_if_hz = (float)sc->f_if;
    cfg.acq_hz = 60.0f;
    if (lpf_hz > 0.0f)
        cfg.lpf_hz = lpf_hz;
    cfg.mode = mode;
    rc = eczas_demod_init(d, &cfg, NULL, demod_on_frame, demod_on_stats, g);
    if (rc == 0)
        eczas_demod_process(d, pcm, n);
    free(d);
    free(pcm);
    return rc;
}

static int DEMOD_UNUSED demod_find(const demod_grab_t *g, int64_t t0_q16, double fs, double window_ms)
{
    int i;
    int best = -1;
    double best_ms = 1.0e9;

    for (i = 0; i < g->n; i++) {
        double ms = fabs((double)(g->fr[i].t0_q16 - t0_q16) / 65536.0 / fs * 1.0e3);
        if (ms < best_ms) {
            best_ms = ms;
            best = i;
        }
    }
    if (best < 0 || best_ms > window_ms)
        return -1;
    return best;
}

static int DEMOD_UNUSED demod_ok_star(const uint8_t b[12], int64_t *unix_out)
{
    uint8_t out[12];
    eczas_time_fields_t f;
    eczas_frame_status_t st;

    st = eczas_frame_decode(b, out, &f, NULL);
    if (st != ECZAS_FRAME_OK && st != ECZAS_FRAME_OK_RS && st != ECZAS_FRAME_OK_SK1)
        return 0;
    if (unix_out)
        *unix_out = eczas_fields_to_unix(&f);
    return 1;
}

static int DEMOD_UNUSED demod_hamming(const uint8_t *a, const uint8_t *b)
{
    int i;
    int n = 0;

    for (i = 0; i < 12; i++) {
        unsigned x = (unsigned)a[i] ^ (unsigned)b[i];
        while (x) {
            n += (int)(x & 1u);
            x >>= 1;
        }
    }
    return n;
}

static void DEMOD_UNUSED demod_base(eczas_synth_config_t *sc, double fs, double seconds, double cnr)
{
    eczas_synth_config_init(sc);
    sc->fs = fs;
    sc->f_if = 988.7;
    sc->duration_s = seconds;
    sc->awgn = 1;
    sc->cnr_db = cnr;
    sc->slots = ECZAS_SLOT_ALL_TIME;
    sc->seed = 3;
}

#endif
