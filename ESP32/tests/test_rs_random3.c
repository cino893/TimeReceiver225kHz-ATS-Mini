#include "check.h"
#include "eczas/frame.h"
#include "eczas/rs.h"
#include "vectors/frames.h"
#include "xorshift.h"

#include <stdio.h>
#include <string.h>

#define TRIALS 10000
#define SEED 0xEC7A501ULL

static unsigned rnd_below(uint64_t *st, unsigned n)
{
    return (unsigned)(eczas_xorshift64star(st) % n);
}

int main(void)
{
    uint8_t bases[4][15];
    uint64_t st = SEED;
    int t;
    int i;

    memset(bases[0], 0, 15);
    for (i = 0; i < 3; i++)
        eczas_frame_extract_cw(ECZAS_VEC_A[i].bytes, bases[i + 1]);

    for (t = 0; t < TRIALS; t++) {
        int which = (int)(t % 4);
        uint8_t cw[15];
        int used[15];
        int pos[3];
        int nerr;
        int k;

        memcpy(cw, bases[which], 15);
        memset(used, 0, sizeof used);
        for (k = 0; k < 3; k++) {
            unsigned p;
            unsigned e;
            do {
                p = rnd_below(&st, 15);
            } while (used[p]);
            used[p] = 1;
            pos[k] = (int)p;
            e = 1u + rnd_below(&st, 15);
            cw[p] = (uint8_t)(cw[p] ^ e);
        }
        nerr = eczas_rs_decode(cw);
        CHECK_EQ_INT(nerr, 3);
        CHECK(memcmp(cw, bases[which], 15) == 0);
        if (checks_failed) {
            fprintf(stderr, "trial %d codeword %d positions %d %d %d\n",
                t, which, pos[0], pos[1], pos[2]);
            break;
        }
    }

    printf("rs_random_3: seed=0x%llX trials=%d\n",
        (unsigned long long)SEED, TRIALS);
    return check_summary("rs_random_3");
}
