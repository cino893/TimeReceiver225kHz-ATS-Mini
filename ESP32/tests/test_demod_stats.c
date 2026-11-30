#include "check.h"

#include "eczas/demod.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 3 s of 2048 + 200*sin(2*pi*988.7*t) at 40 kHz, in 400-sample chunks.
 * After the DC block the tone's RMS is 200/sqrt(2) = 141.4 codes.
 * The first stats callback is the filter transient. adc_min and adc_max
 * stay the raw converter codes. */

enum {
    FS = 40000,
    SECONDS = 3,
    CHUNK = 400,
    N = FS * SECONDS,
    STATS_CAP = 8
};

typedef struct stats_grab {
    eczas_demod_stats_t st[STATS_CAP];
    int n;
} stats_grab_t;

static void on_stats(void *user, const eczas_demod_stats_t *st)
{
    stats_grab_t *g = user;

    if (g->n < STATS_CAP)
        g->st[g->n] = *st;
    g->n++;
}

int main(void)
{
    eczas_demod_t *d;
    eczas_demod_config_t cfg;
    stats_grab_t g;
    int16_t buf[CHUNK];
    int base, k, i;
    int rc;

    memset(&g, 0, sizeof g);
    d = calloc(1, sizeof *d);
    CHECK(d != NULL);
    if (!d)
        return check_summary("demod_stats");

    eczas_demod_config_init(&cfg);
    cfg.fs_in = FS;
    cfg.f_if_hz = 988.7f;
    cfg.mode = ECZAS_DEMOD_BOTH;
    rc = eczas_demod_init(d, &cfg, NULL, NULL, on_stats, &g);
    CHECK(rc == 0);
    if (rc != 0) {
        free(d);
        return check_summary("demod_stats");
    }

    for (base = 0; base < N; base += CHUNK) {
        for (k = 0; k < CHUNK; k++) {
            double t = (double)(base + k) / (double)FS;
            double s = 2048.0 + 200.0 * sin(2.0 * M_PI * 988.7 * t);
            buf[k] = (int16_t)llround(s);
        }
        eczas_demod_process(d, buf, CHUNK);
    }

    printf("demod_stats callbacks %d\n", g.n);
    for (i = 0; i < g.n && i < STATS_CAP; i++) {
        printf("stats[%d] adc_rms %.2f adc_min %d adc_max %d\n",
            i, (double)g.st[i].adc_rms, g.st[i].adc_min, g.st[i].adc_max);
    }
    fflush(stdout);

    CHECK_EQ_INT(g.n, 3);
    for (i = 1; i < g.n && i < STATS_CAP; i++) {
        CHECK(g.st[i].adc_rms >= 134.0f);
        CHECK(g.st[i].adc_rms <= 149.0f);
        CHECK(g.st[i].adc_min >= 1848 - 4);
        CHECK(g.st[i].adc_min <= 1848 + 4);
        CHECK(g.st[i].adc_max >= 2248 - 4);
        CHECK(g.st[i].adc_max <= 2248 + 4);
    }

    free(d);
    return check_summary("demod_stats");
}
