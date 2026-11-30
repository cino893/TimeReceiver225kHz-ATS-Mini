#include "test_demod_util.h"

/* 8 kHz, 30 min, CNR 30 dB, a time frame in every slot, 80-sample chunks.
 * A crystal-class sample clock must keep the frames and the reported t0.
 * One-shot and chunked runs of the same PCM must agree byte for byte:
 * the fit is causal, so the chunk boundary is not an input. */

enum { CHUNK = 80, GRAB_CAP = 800 };

static int demod_pcm(const int16_t *pcm, size_t n, int fs, float f_if,
                     size_t chunk, demod_grab_t *g)
{
    eczas_demod_t *d;
    eczas_demod_config_t cfg;
    size_t off;
    int rc;

    d = calloc(1, sizeof *d);
    if (!d)
        return -1;
    eczas_demod_config_init(&cfg);
    cfg.fs_in = fs;
    cfg.f_if_hz = f_if;
    cfg.acq_hz = 60.0f;
    cfg.mode = ECZAS_DEMOD_BOTH;
    rc = eczas_demod_init(d, &cfg, NULL, demod_on_frame, demod_on_stats, g);
    if (rc == 0) {
        if (chunk == 0 || chunk >= n) {
            eczas_demod_process(d, pcm, n);
        } else {
            for (off = 0; off < n; ) {
                size_t c = chunk;
                if (off + c > n)
                    c = n - off;
                eczas_demod_process(d, pcm + off, c);
                off += c;
            }
        }
    }
    free(d);
    return rc;
}

static int same_bytes_and_t0(const demod_grab_t *a, const demod_grab_t *b)
{
    int i;

    if (a->n != b->n)
        return 0;
    for (i = 0; i < a->n; i++) {
        if (a->fr[i].t0_q16 != b->fr[i].t0_q16)
            return 0;
        if (memcmp(a->fr[i].bytes, b->fr[i].bytes, 12) != 0)
            return 0;
    }
    return 1;
}

/* ok/nt count time frames whose OK* Unix second matches. max_ms is the
 * worst |t0 - truth| from the third time frame on (index 2). */
static void score(const eczas_truth_t *tr, const demod_grab_t *g, double fs,
                  int *ok, int *nt, double *max_ms, double *e0, double *e1, double *e2)
{
    int i;
    int k = 0;

    *ok = 0;
    *nt = 0;
    *max_ms = 0.0;
    *e0 = *e1 = *e2 = 0.0;
    for (i = 0; i < (int)tr->n_frames; i++) {
        int j;
        int best = -1;
        double best_ms = 1.0e9;
        double signed_ms = 0.0;
        int64_t unix_sec = 0;

        if (tr->frames[i].type != ECZAS_TRUTH_TIME)
            continue;
        for (j = 0; j < g->n; j++) {
            double ms = fabs((double)(g->fr[j].t0_q16 - tr->frames[i].t0_q16)
                / 65536.0 / fs * 1.0e3);
            if (ms < best_ms) {
                best_ms = ms;
                best = j;
                signed_ms = (double)(g->fr[j].t0_q16 - tr->frames[i].t0_q16)
                    / 65536.0 / fs * 1.0e3;
            }
        }
        if (k == 0)
            *e0 = (best >= 0) ? signed_ms : 1.0e9;
        if (k == 1)
            *e1 = (best >= 0) ? signed_ms : 1.0e9;
        if (k == 2)
            *e2 = (best >= 0) ? signed_ms : 1.0e9;
        /* A missed frame has no t0. The 99% bar counts it; the 0.2 ms
         * bar is the error of frames that were actually emitted. */
        if (k >= 2 && best >= 0 && best_ms <= 50.0 && best_ms > *max_ms)
            *max_ms = best_ms;
        (*nt)++;
        if (best >= 0 && best_ms <= 50.0 && !g->fr[best].foreign
            && demod_ok_star(g->fr[best].bytes, &unix_sec)
            && unix_sec == tr->frames[i].unix_sec)
            (*ok)++;
        k++;
    }
}

static void one_ppm(double ppm, int compare_chunks)
{
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    demod_grab_t chunked;
    demod_grab_t whole;
    int16_t *pcm = NULL;
    size_t n = 0;
    int fs;
    int ok = 0, nt = 0;
    double max_ms = 0, e0 = 0, e1 = 0, e2 = 0;

    demod_base(&sc, 8000.0, 1800.0, 30.0);
    sc.clock_ppm = ppm;
    sc.slots = ECZAS_SLOT_ALL_TIME;
    memset(&tr, 0, sizeof tr);
    eczas_truth_init(&tr);
    CHECK(demod_grab_init(&chunked, GRAB_CAP) == 0);
    CHECK(eczas_synth_render(&sc, &pcm, &n, &tr) == 0);
    fs = (int)(sc.fs + 0.5);
    CHECK(demod_pcm(pcm, n, fs, (float)sc.f_if, CHUNK, &chunked) == 0);
    score(&tr, &chunked, sc.fs, &ok, &nt, &max_ms, &e0, &e1, &e2);
    printf("clock %+4.0f ppm: OK* %d/%d (%.2f%%) max|t0|from3 %.4f ms"
           "  t0 %+.4f %+.4f %+.4f ms\n",
           ppm, ok, nt, nt ? 100.0 * (double)ok / (double)nt : 0.0,
           max_ms, e0, e1, e2);
    CHECK(nt >= 500);
    CHECK(ok * 100 >= 99 * nt);
    CHECK(max_ms <= 0.2);

    if (compare_chunks) {
        CHECK(demod_grab_init(&whole, GRAB_CAP) == 0);
        CHECK(demod_pcm(pcm, n, fs, (float)sc.f_if, 0, &whole) == 0);
        printf("clock %+4.0f ppm: one-shot %d frames, chunks %d, identical %d\n",
               ppm, whole.n, chunked.n, same_bytes_and_t0(&whole, &chunked));
        CHECK(same_bytes_and_t0(&whole, &chunked));
        demod_grab_free(&whole);
    }

    free(pcm);
    demod_grab_free(&chunked);
    eczas_truth_free(&tr);
}

int main(void)
{
    static const double ppms[] = {-200.0, -50.0, -20.0, 0.0, 20.0, 50.0, 200.0};
    int i;

    for (i = 0; i < (int)(sizeof ppms / sizeof ppms[0]); i++) {
        int cmp = (ppms[i] == 0.0 || ppms[i] == 50.0);
        one_ppm(ppms[i], cmp);
    }
    return check_summary("demod_clock");
}
