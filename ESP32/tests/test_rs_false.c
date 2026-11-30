#include "check.h"
#include "eczas/frame.h"
#include "vectors/frames.h"
#include "xorshift.h"

#include <stdio.h>
#include <string.h>

#define TRIALS 10000
#define SEED 0xA5A5EC7A01ULL

static unsigned rnd_below(uint64_t *st, unsigned n)
{
    return (unsigned)(eczas_xorshift64star(st) % n);
}

int main(void)
{
    const uint8_t *base = ECZAS_VEC_A[0].bytes;
    uint64_t st = SEED;
    int accepted = 0;
    int t;
    uint8_t clean_out[12];
    eczas_time_fields_t clean_fields;
    int clean_nerr = -1;
    eczas_frame_status_t clean;

    clean = eczas_frame_decode(base, clean_out, &clean_fields, &clean_nerr);
    CHECK_EQ_INT(clean, ECZAS_FRAME_OK);

    for (t = 0; t < TRIALS; t++) {
        uint8_t frame[12];
        uint8_t cw[15];
        uint8_t out[12];
        int used[15];
        int weight = 4 + (t % 3);
        int k;
        int nerr = 0;
        eczas_frame_status_t status;

        memcpy(frame, base, 12);
        eczas_frame_extract_cw(frame, cw);
        memset(used, 0, sizeof used);
        for (k = 0; k < weight; k++) {
            unsigned p;
            unsigned e;
            do {
                p = rnd_below(&st, 15);
            } while (used[p]);
            used[p] = 1;
            e = 1u + rnd_below(&st, 15);
            cw[p] = (uint8_t)((cw[p] ^ e) & 0x0F);
        }
        eczas_frame_insert_cw(frame, cw);

        status = eczas_frame_decode(frame, out, NULL, &nerr);
        if (status == ECZAS_FRAME_OK || status == ECZAS_FRAME_OK_RS
            || status == ECZAS_FRAME_OK_SK1)
            accepted++;
    }

    printf("false-accept fraction %.6f (%d/%d)\n",
        (double)accepted / (double)TRIALS, accepted, TRIALS);
    fflush(stdout);

    /* 0.3% of 10000 is 30. Keep the comparison in integers. */
    CHECK(accepted * 1000 <= TRIALS * 3);
    CHECK_EQ_INT(TRIALS, 10000);
    return check_summary("rs_false_accept_4_6");
}
