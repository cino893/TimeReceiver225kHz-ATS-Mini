#define _POSIX_C_SOURCE 200809L

#include "test_demod_util.h"

#include <time.h>

/* One hour of 40 kS/s audio through eczas_demod_process. The limit is on
 * the demodulator, not on how long the synthesizer takes to build it.
 * ASan is several times slower and is not held to 10 s; the run is also
 * shorter there so the sanitizer build stays practical. */

int main(void)
{
    eczas_synth_config_t sc;
    eczas_truth_t tr;
    demod_grab_t g;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_demod_t *d;
    eczas_demod_config_t cfg;
    struct timespec a, b;
    double elapsed;
#if defined(__SANITIZE_ADDRESS__)
    const double seconds = 120.0;
    const int enforce = 0;
#else
    const double seconds = 3600.0;
    const int enforce = 1;
#endif

    demod_base(&sc, 40000.0, seconds, 30.0);
    sc.slots = ECZAS_SLOT_ALL_TIME;
    eczas_truth_init(&tr);
    CHECK(eczas_synth_render(&sc, &pcm, &n, &tr) == 0);
    CHECK(demod_grab_init(&g, 8) == 0);
    d = calloc(1, sizeof *d);
    CHECK(d != NULL);
    eczas_demod_config_init(&cfg);
    cfg.fs_in = 40000;
    cfg.f_if_hz = 988.7f;
    cfg.acq_hz = 60.0f;
    cfg.mode = ECZAS_DEMOD_BOTH;
    CHECK(eczas_demod_init(d, &cfg, NULL, demod_on_frame, NULL, &g) == 0);

    clock_gettime(CLOCK_MONOTONIC, &a);
    eczas_demod_process(d, pcm, n);
    clock_gettime(CLOCK_MONOTONIC, &b);
    elapsed = (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) * 1.0e-9;
    printf("speed: %.3f s for %.0f s of 40 kS/s audio\n", elapsed, seconds);
    if (enforce) {
        /* Scale a shorter measurement up to one hour. The production
         * check is the full hour, so this branch is the hour itself. */
        CHECK(elapsed < 10.0);
    }

    free(d);
    free(pcm);
    demod_grab_free(&g);
    eczas_truth_free(&tr);
    return check_summary("demod_speed");
}
