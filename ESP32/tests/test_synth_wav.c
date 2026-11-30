#include "check.h"
#include "synth.h"
#include "wavio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void expect_identical(const int16_t *a, const int16_t *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            fprintf(stderr, "sample %zu: %d != %d\n", i, (int)a[i], (int)b[i]);
            CHECK(0);
            return;
        }
    }
    CHECK(1);
}

static void roundtrip_buf(const int16_t *x, size_t n, int32_t rate)
{
    int16_t *y = NULL;
    size_t ny = 0;
    int32_t got_rate = 0;

    CHECK_EQ_INT(eczas_wav_write("/tmp/eczas_t02_rt.wav", rate, x, n), 0);
    CHECK_EQ_INT(eczas_wav_read("/tmp/eczas_t02_rt.wav", &got_rate, &y, &ny), 0);
    CHECK_EQ_INT(got_rate, rate);
    CHECK_EQ_INT(ny, n);
    if (y && ny == n)
        expect_identical(x, y, n);
    free(y);
    y = NULL;

    CHECK_EQ_INT(eczas_raw_write("/tmp/eczas_t02_rt.s16", x, n), 0);
    CHECK_EQ_INT(eczas_raw_read("/tmp/eczas_t02_rt.s16", &y, &ny), 0);
    CHECK_EQ_INT(ny, n);
    if (y && ny == n)
        expect_identical(x, y, n);
    free(y);
    remove("/tmp/eczas_t02_rt.wav");
    remove("/tmp/eczas_t02_rt.s16");
}

int main(void)
{
    static const int16_t edges[] = {
        0, 1, -1, 32767, -32768, 1234, -2222, 42
    };
    int16_t pattern[1000];
    eczas_synth_config_t cfg;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    size_t i;

    roundtrip_buf(edges, sizeof edges / sizeof edges[0], 8000);

    for (i = 0; i < 1000; i++)
        pattern[i] = (int16_t)((int)(i * 17) - 8000);
    roundtrip_buf(pattern, 1000, 48000);

    eczas_truth_init(&tr);
    eczas_synth_config_init(&cfg);
    cfg.duration_s = 0.25;
    cfg.slots = ECZAS_SLOT_NONE;
    cfg.seed = 3;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK(pcm != NULL);
    if (pcm)
        roundtrip_buf(pcm, n, 8000);

    free(pcm);
    eczas_truth_free(&tr);
    return check_summary("wav_roundtrip");
}
