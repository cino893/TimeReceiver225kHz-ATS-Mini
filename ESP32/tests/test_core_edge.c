#include "check.h"
#include "synth.h"

#include "eczas/demod.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct edge_grab {
    eczas_demod_frame_t fr[16];
    int n;
} edge_grab_t;

static void edge_on_frame(void *user, const eczas_demod_frame_t *fr)
{
    edge_grab_t *g = (edge_grab_t *)user;

    if (g->n < 16)
        g->fr[g->n++] = *fr;
}

static void test_demod_init_validation(eczas_demod_t *d)
{
    eczas_demod_config_t cfg;
    static const int bad_fs[] = { 0, 500, 8500, (ECZAS_R_MAX + 1) * 1000 };
    static const float bad_if[] = { 0.0f, -10.0f };
    static const float bad_lpf[] = { 5.0f, 450.0f };
    size_t i;

    eczas_demod_config_init(&cfg);
    CHECK_EQ_INT(eczas_demod_init(NULL, &cfg, NULL, NULL, NULL, NULL), -1);
    CHECK_EQ_INT(eczas_demod_init(d, NULL, NULL, NULL, NULL, NULL), -1);

    for (i = 0; i < sizeof bad_fs / sizeof bad_fs[0]; i++) {
        eczas_demod_config_init(&cfg);
        cfg.fs_in = bad_fs[i];
        CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);
    }

    for (i = 0; i < sizeof bad_if / sizeof bad_if[0]; i++) {
        eczas_demod_config_init(&cfg);
        cfg.f_if_hz = bad_if[i];
        CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);
    }
    eczas_demod_config_init(&cfg);
    cfg.f_if_hz = (float)NAN;
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);

    eczas_demod_config_init(&cfg);
    cfg.acq_hz = 0.0f;
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);
    eczas_demod_config_init(&cfg);
    cfg.acq_hz = (float)NAN;
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);

    for (i = 0; i < sizeof bad_lpf / sizeof bad_lpf[0]; i++) {
        eczas_demod_config_init(&cfg);
        cfg.lpf_hz = bad_lpf[i];
        CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);
    }
    eczas_demod_config_init(&cfg);
    cfg.lpf_hz = (float)NAN;
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);

    eczas_demod_config_init(&cfg);
    cfg.mode = 99;
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);

    eczas_demod_config_init(&cfg);
    cfg.mode = 0;
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), -1);

    eczas_demod_config_init(&cfg);
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), 0);
}

static void test_demod_process_noop_and_reinit(eczas_demod_t *d)
{
    static const int16_t zeros[64] = { 0 };
    eczas_demod_config_t cfg;

    eczas_demod_config_init(&cfg);
    cfg.fs_in = 8000;
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), 0);

    eczas_demod_process(NULL, zeros, 64);
    eczas_demod_process(d, NULL, 64);
    eczas_demod_process(d, zeros, 0);
    eczas_demod_process(d, NULL, 0);
    CHECK_EQ_INT(d->in_count, 0);

    eczas_demod_process(d, zeros, 64);
    CHECK_EQ_INT(d->in_count, 64);
    CHECK(d->bb_count > 0);

    /* Re-initializing an existing instance resets all state cleanly. */
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, NULL, NULL, NULL), 0);
    CHECK_EQ_INT(d->in_count, 0);
    CHECK_EQ_INT(d->bb_count, 0);
}

static void run_chunked(eczas_demod_t *d, const int16_t *pcm, size_t n,
                        size_t chunk, edge_grab_t *out)
{
    eczas_demod_config_t cfg;
    size_t off = 0;

    memset(out, 0, sizeof *out);
    eczas_demod_config_init(&cfg);
    cfg.fs_in = 8000;
    cfg.f_if_hz = 988.7f;
    cfg.acq_hz = 60.0f;
    cfg.mode = ECZAS_DEMOD_BOTH;
    CHECK_EQ_INT(eczas_demod_init(d, &cfg, NULL, edge_on_frame, NULL, out), 0);

    while (off < n) {
        size_t take = n - off;
        if (take > chunk)
            take = chunk;
        eczas_demod_process(d, pcm + off, take);
        off += take;
    }
}

static void test_chunk_size_invariance(eczas_demod_t *d)
{
    static const size_t chunks[] = { 1, 7, 137 };
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    edge_grab_t bulk;
    size_t ci;

    eczas_truth_init(&tr);
    eczas_synth_config_init(&sc);
    sc.fs = 8000.0;
    sc.f_if = 988.7;
    sc.duration_s = 12.0;
    sc.awgn = 1;
    sc.cnr_db = 30.0;
    sc.slots = ECZAS_SLOT_ALL_TIME;
    sc.seed = 3;

    CHECK_EQ_INT(eczas_synth_render(&sc, &pcm, &n, &tr), 0);
    CHECK(pcm != NULL && n > 0);
    if (!pcm || n == 0) {
        free(pcm);
        eczas_truth_free(&tr);
        return;
    }

    run_chunked(d, pcm, n, n, &bulk);
    CHECK(bulk.n >= 3);

    for (ci = 0; ci < sizeof chunks / sizeof chunks[0]; ci++) {
        edge_grab_t g;
        int k;

        run_chunked(d, pcm, n, chunks[ci], &g);
        CHECK_EQ_INT(g.n, bulk.n);
        if (g.n != bulk.n)
            continue;
        for (k = 0; k < bulk.n; k++) {
            CHECK(memcmp(g.fr[k].bytes, bulk.fr[k].bytes, 12) == 0);
            CHECK_EQ_INT(g.fr[k].t0_q16, bulk.fr[k].t0_q16);
            CHECK_EQ_INT(g.fr[k].detector, bulk.fr[k].detector);
            CHECK_EQ_INT(g.fr[k].foreign, bulk.fr[k].foreign);
        }
    }

    free(pcm);
    eczas_truth_free(&tr);
}

int main(void)
{
    eczas_demod_t *d = (eczas_demod_t *)calloc(1, sizeof *d);

    CHECK(d != NULL);
    if (d) {
        test_demod_init_validation(d);
        test_demod_process_noop_and_reinit(d);
        test_chunk_size_invariance(d);
    }
    free(d);
    return check_summary("core_edge");
}
