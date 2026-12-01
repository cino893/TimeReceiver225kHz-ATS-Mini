#include "test_demod_util.h"

/* OK* frames whose UTC is not a transmitted time. 900 s, 8 kHz, a time
 * frame every 3 s. The repair budget has to keep that count at or under
 * 0.3% of the transmitted time frames (2 of 900). */

static int utc_is_truth(const eczas_truth_t *tr, int64_t unix_sec)
{
    int i;

    for (i = 0; i < (int)tr->n_frames; i++) {
        if (tr->frames[i].type != ECZAS_TRUTH_TIME)
            continue;
        if (tr->frames[i].unix_sec == unix_sec)
            return 1;
    }
    return 0;
}

static void one(const char *label, int mode, double cnr, unsigned long long seed)
{
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    demod_grab_t g;
    int i;
    int tx = 0;
    int good = 0;
    int bad = 0;

    demod_base(&sc, 8000.0, 900.0, cnr);
    sc.seed = (uint64_t)seed;
    CHECK(demod_grab_init(&g, 4096) == 0);
    memset(&tr, 0, sizeof tr);
    CHECK(demod_run(&sc, mode, 0.0f, &g, &tr) == 0);

    for (i = 0; i < (int)tr.n_frames; i++) {
        if (tr.frames[i].type == ECZAS_TRUTH_TIME)
            tx++;
    }
    for (i = 0; i < g.n; i++) {
        int64_t unix_sec = 0;
        int nerr = 0;
        uint8_t out[12];
        eczas_time_fields_t fields;
        eczas_frame_status_t st;

        if (g.fr[i].foreign)
            continue;
        if (!demod_ok_star(g.fr[i].bytes, &unix_sec))
            continue;
        st = eczas_frame_decode(g.fr[i].bytes, out, &fields, &nerr);
        CHECK(st == ECZAS_FRAME_OK || st == ECZAS_FRAME_OK_RS || st == ECZAS_FRAME_OK_SK1);
        CHECK(g.fr[i].n_flip >= 0 && g.fr[i].n_flip <= 3);
        CHECK(g.fr[i].n_slip >= 0 && g.fr[i].n_slip <= 2);
        CHECK(g.fr[i].n_flip == 0 || g.fr[i].n_slip == 0);
        if (nerr < 0)
            nerr = 0;
        CHECK(g.fr[i].n_flip + g.fr[i].n_slip + nerr <= 4);
        if (utc_is_truth(&tr, unix_sec))
            good++;
        else
            bad++;
    }
    printf("false-accept %s CNR %.0f seed %llu: good %d bad %d of %d time frames\n",
           label, cnr, seed, good, bad, tx);
    fflush(stdout);
    CHECK(g.n < g.cap);
    CHECK(tx > 0);
    /* 0.3% : bad/tx <= 0.003, which is <= 2 when tx is 900. */
    CHECK((long)bad * 1000 <= 3L * (long)tx);
    demod_grab_free(&g);
    eczas_truth_free(&tr);
}

int main(void)
{
    static const double cnrs[] = {8.0, 10.0, 12.0};
    static const unsigned long long seeds[] = {5, 6, 7};
    int c, s;

    for (c = 0; c < 3; c++) {
        for (s = 0; s < 3; s++)
            one("both", ECZAS_DEMOD_BOTH, cnrs[c], seeds[s]);
    }
    for (s = 0; s < 3; s++)
        one("differential", ECZAS_DEMOD_DIFFERENTIAL, 12.0, seeds[s]);
    return check_summary("demod_false_accept");
}
