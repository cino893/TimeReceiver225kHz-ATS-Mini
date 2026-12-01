#include "test_demod_util.h"

/* Error-free means eczas_frame_decode returns OK / OK_RS / OK_SK1 and the
 * recovered Unix second is the transmitter's. BER counts channel-bit
 * disagreements, with a missed frame charged as 96 errors.
 *
 * enforce = 0 prints the row and does not apply the bar. The differential
 * CNR 15 dB row is that print: an ideal coherent detector is what 95% at
 * 15 dB would require of the differential fallback. */

static void one(const char *label, int mode, double cnr, double need, int enforce)
{
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    demod_grab_t g;
    int i;
    int n = 0;
    int ok = 0;
    int bits = 0;
    int biterr = 0;

    demod_base(&sc, 8000.0, 180.0, cnr);
    CHECK(demod_grab_init(&g, 200) == 0);
    memset(&tr, 0, sizeof tr);
    CHECK(demod_run(&sc, mode, 0.0f, &g, &tr) == 0);

    for (i = 0; i < (int)tr.n_frames; i++) {
        int j;
        int64_t unix_sec = 0;
        if (tr.frames[i].type != ECZAS_TRUTH_TIME)
            continue;
        n++;
        bits += 96;
        j = demod_find(&g, tr.frames[i].t0_q16, sc.fs, 100.0);
        if (j < 0) {
            biterr += 96;
            continue;
        }
        biterr += demod_hamming(g.fr[j].bytes, tr.frames[i].bytes);
        if (demod_ok_star(g.fr[j].bytes, &unix_sec) && unix_sec == tr.frames[i].unix_sec)
            ok++;
    }
    {
        double fer = n ? 1.0 - (double)ok / (double)n : 1.0;
        double ber = bits ? (double)biterr / (double)bits : 1.0;
        printf("snr %s CNR %.0f: OK* %d/%d (%.1f%%) BER %.5f FER %.4f\n",
            label, cnr, ok, n, n ? 100.0 * (double)ok / (double)n : 0.0, ber, fer);
        CHECK(n > 0);
        if (enforce)
            CHECK((double)ok >= need * (double)n);
    }
    demod_grab_free(&g);
    eczas_truth_free(&tr);
}

int main(void)
{
    /* Review §6 ideal detector, Z06 budget, same 60-frame length. Print
     * only: coherent 10 dB 44%, 12 dB 91%, 15 dB 100%. Not measured here
     * and not asserted. */
    printf("snr genie review-sec6 budget<=4 (not asserted): "
           "CNR 10 44%%, CNR 12 91%%, CNR 15 100%%\n");
    one("coherent", ECZAS_DEMOD_COHERENT, 15.0, 0.99, 1);
    one("coherent", ECZAS_DEMOD_COHERENT, 12.0, 0.80, 1);
    one("coherent", ECZAS_DEMOD_COHERENT, 10.0, 0.20, 1);
    one("differential", ECZAS_DEMOD_DIFFERENTIAL, 20.0, 0.95, 1);
    one("differential", ECZAS_DEMOD_DIFFERENTIAL, 15.0, 0.0, 0);
    return check_summary("demod_snr");
}
