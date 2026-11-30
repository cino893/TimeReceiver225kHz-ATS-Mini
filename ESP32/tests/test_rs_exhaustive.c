#include "check.h"
#include "eczas/frame.h"
#include "eczas/rs.h"
#include "vectors/frames.h"

#include <stdio.h>
#include <string.h>

static int correct_pattern(const uint8_t orig[15], const uint8_t got[15],
                           int nerr, int expect)
{
    CHECK_EQ_INT(nerr, expect);
    CHECK(memcmp(got, orig, 15) == 0);
    return checks_failed ? -1 : 0;
}

static int exhaust_one(const char *name, const uint8_t orig[15])
{
    int i, j, ei, ej;
    int patterns = 0;

    for (i = 0; i < 15; i++) {
        for (ei = 1; ei < 16; ei++) {
            uint8_t cw[15];
            int nerr;
            memcpy(cw, orig, 15);
            cw[i] = (uint8_t)(cw[i] ^ ei);
            nerr = eczas_rs_decode(cw);
            if (correct_pattern(orig, cw, nerr, 1) != 0) {
                fprintf(stderr, "%s 1-symbol pos %d err %d\n", name, i, ei);
                return -1;
            }
            patterns++;
        }
    }

    for (i = 0; i < 15; i++) {
        for (j = i + 1; j < 15; j++) {
            for (ei = 1; ei < 16; ei++) {
                for (ej = 1; ej < 16; ej++) {
                    uint8_t cw[15];
                    int nerr;
                    memcpy(cw, orig, 15);
                    cw[i] = (uint8_t)(cw[i] ^ ei);
                    cw[j] = (uint8_t)(cw[j] ^ ej);
                    nerr = eczas_rs_decode(cw);
                    if (correct_pattern(orig, cw, nerr, 2) != 0) {
                        fprintf(stderr, "%s 2-symbol %d,%d err %d,%d\n",
                            name, i, j, ei, ej);
                        return -1;
                    }
                    patterns++;
                }
            }
        }
    }

    CHECK_EQ_INT(patterns, 23850);
    printf("%s: %d patterns corrected\n", name, patterns);
    return 0;
}

static void load_frame(const uint8_t frame[12], uint8_t cw[15])
{
    eczas_frame_extract_cw(frame, cw);
}

int main(void)
{
    uint8_t zero[15];
    uint8_t cw[15];
    uint8_t parity[6];
    int i;

    memset(zero, 0, sizeof zero);
    eczas_rs_encode(zero, parity);
    CHECK(memcmp(parity, zero, 6) == 0);
    CHECK_EQ_INT(eczas_rs_decode(zero), 0);

    for (i = 0; i < ECZAS_VEC_A_COUNT; i++) {
        uint8_t data[9];
        load_frame(ECZAS_VEC_A[i].bytes, cw);
        memcpy(data, cw, 9);
        eczas_rs_encode(data, parity);
        CHECK(memcmp(parity, cw + 9, 6) == 0);
        if (checks_failed)
            return check_summary("rs_exhaustive_1_2");
    }

    if (exhaust_one("all-zero", zero) != 0)
        return check_summary("rs_exhaustive_1_2");

    for (i = 0; i < 3; i++) {
        char name[32];
        load_frame(ECZAS_VEC_A[i].bytes, cw);
        snprintf(name, sizeof name, "A[%d]", i);
        if (exhaust_one(name, cw) != 0)
            return check_summary("rs_exhaustive_1_2");
    }

    return check_summary("rs_exhaustive_1_2");
}
