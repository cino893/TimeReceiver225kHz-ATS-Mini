#include "test_demod_util.h"

/* Each impairment on its own, CNR 20 dB, at least 99% of time frames
 * error-free. Six minutes makes a single acquisition miss still 99%. */

enum { SECONDS = 600 };

static void apply(eczas_synth_config_t *sc, const char *kind)
{
    if (strcmp(kind, "if+") == 0)
        sc->freq_offset_hz = 30.0;
    else if (strcmp(kind, "if-") == 0)
        sc->freq_offset_hz = -30.0;
    else if (strcmp(kind, "drift") == 0)
        sc->freq_drift_hz_s = 0.1;
    else if (strcmp(kind, "D32.4") == 0)
        sc->depth_deg = 32.4;
    else if (strcmp(kind, "D39.6") == 0)
        sc->depth_deg = 39.6;
    else if (strcmp(kind, "ramp1") == 0)
        sc->ramp_ms = 1.0;
    else if (strcmp(kind, "ramp10") == 0)
        sc->ramp_ms = 10.0;
    else if (strcmp(kind, "ramp19") == 0)
        sc->ramp_ms = 19.0;
    else if (strcmp(kind, "invert") == 0)
        sc->invert_phase = 1;
    else if (strcmp(kind, "680C") == 0)
        sc->preamble_680c = 1;
    else if (strcmp(kind, "am+dcc") == 0) {
        sc->am_rms = 0.3;
        sc->dcc_db = 6.4;
    }
}

static void one(const char *kind)
{
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    demod_grab_t g;
    int i;
    int n = 0;
    int ok = 0;

    demod_base(&sc, 8000.0, (double)SECONDS, 20.0);
    apply(&sc, kind);
    CHECK(demod_grab_init(&g, 400) == 0);
    memset(&tr, 0, sizeof tr);
    CHECK(demod_run(&sc, ECZAS_DEMOD_BOTH, 0.0f, &g, &tr) == 0);
    for (i = 0; i < (int)tr.n_frames; i++) {
        int j;
        int64_t unix_sec = 0;
        if (tr.frames[i].type != ECZAS_TRUTH_TIME)
            continue;
        n++;
        j = demod_find(&g, tr.frames[i].t0_q16, sc.fs, 50.0);
        if (j >= 0 && demod_ok_star(g.fr[j].bytes, &unix_sec)
            && unix_sec == tr.frames[i].unix_sec)
            ok++;
    }
    printf("offset %s: OK* %d/%d (%.1f%%)\n",
        kind, ok, n, n ? 100.0 * (double)ok / (double)n : 0.0);
    CHECK(n >= 30);
    CHECK((double)ok >= 0.99 * (double)n);
    demod_grab_free(&g);
    eczas_truth_free(&tr);
}

int main(void)
{
    static const char *kinds[] = {
        "if+", "if-", "drift", "D32.4", "D39.6",
        "ramp1", "ramp10", "ramp19", "invert", "680C", "am+dcc"
    };
    int i;

    for (i = 0; i < (int)(sizeof kinds / sizeof kinds[0]); i++)
        one(kinds[i]);
    return check_summary("demod_offsets");
}
