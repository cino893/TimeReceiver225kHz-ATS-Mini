#include "test_demod_util.h"

/* 20 min, CNR 30 dB, both sample rates. Every time frame decodes and its
 * t0 is within 0.2 ms of the transmitter. Every 0x1F slot is reported as
 * a foreign frame. */

static void one_rate(double fs)
{
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    demod_grab_t g;
    int i;
    int time_n = 0;
    int time_ok = 0;
    int decoy_n = 0;
    int decoy_ok = 0;
    double max_ms = 0.0;

    demod_base(&sc, fs, 20.0 * 60.0, 30.0);
    sc.slots = ECZAS_SLOT_TIME_AND_DECOY;
    CHECK(demod_grab_init(&g, 800) == 0);
    memset(&tr, 0, sizeof tr);
    CHECK(demod_run(&sc, ECZAS_DEMOD_BOTH, 0.0f, &g, &tr) == 0);

    for (i = 0; i < (int)tr.n_frames; i++) {
        int j = demod_find(&g, tr.frames[i].t0_q16, fs, 5.0);
        if (tr.frames[i].type == ECZAS_TRUTH_DECOY) {
            decoy_n++;
            if (j >= 0 && g.fr[j].foreign)
                decoy_ok++;
            continue;
        }
        time_n++;
        if (j < 0)
            continue;
        {
            double ms = fabs((double)(g.fr[j].t0_q16 - tr.frames[i].t0_q16)
                / 65536.0 / fs * 1.0e3);
            int64_t unix_sec = 0;
            if (ms > max_ms)
                max_ms = ms;
            if (!g.fr[j].foreign && demod_ok_star(g.fr[j].bytes, &unix_sec)
                && unix_sec == tr.frames[i].unix_sec && ms <= 0.2)
                time_ok++;
        }
    }
    printf("clean fs %.0f: time %d/%d decoy %d/%d max|dt| %.3f ms stats %d\n",
        fs, time_ok, time_n, decoy_ok, decoy_n, max_ms, g.stats);
    CHECK(time_n > 0);
    CHECK(time_ok == time_n);
    CHECK(decoy_n > 0);
    CHECK(decoy_ok == decoy_n);
    CHECK(max_ms <= 0.2);
    CHECK(g.stats >= (int)sc.duration_s - 2);

    demod_grab_free(&g);
    eczas_truth_free(&tr);
}

int main(void)
{
    one_rate(8000.0);
    one_rate(40000.0);
    return check_summary("demod_clean");
}
