#include "check.h"
#include "eczas/frame.h"
#include "vectors/frames.h"

#include <stdio.h>
#include <string.h>

static const eczas_frame_status_t B_STATUS[4] = {
    ECZAS_FRAME_OK_RS,
    ECZAS_FRAME_OK_SK1,
    ECZAS_FRAME_BAD_STATIC,
    ECZAS_FRAME_BAD_STATIC
};

static void expect_bytes(const char *what, const uint8_t *got, const uint8_t *exp, int n)
{
    if (memcmp(got, exp, (size_t)n) != 0) {
        int i;
        fprintf(stderr, "FAIL %s\n got:", what);
        for (i = 0; i < n; i++)
            fprintf(stderr, " %02X", got[i]);
        fprintf(stderr, "\n exp:");
        for (i = 0; i < n; i++)
            fprintf(stderr, " %02X", exp[i]);
        fprintf(stderr, "\n");
        checks_failed++;
    }
    checks_run++;
}

int main(void)
{
    static const uint8_t descrambled[5] = {0xA7, 0xB6, 0x65, 0x2D, 0x20};
    uint8_t payload[5];
    int i;

    /* Plan section 3.3: descramble of the first on-air frame. */
    memcpy(payload, ECZAS_VEC_A[0].bytes + 3, 5);
    eczas_scramble(payload);
    expect_bytes("descramble bytes 3..7", payload, descrambled, 5);
    {
        uint8_t clear[8];
        eczas_time_fields_t f;
        memcpy(clear, ECZAS_VEC_A[0].bytes, 8);
        eczas_scramble(clear + 3);
        eczas_unpack_fields(clear, &f);
        CHECK_EQ_INT(f.n3, 258787930);
        CHECK_EQ_INT(f.tz, 2);
        CHECK_EQ_INT(f.ls, 0);
        CHECK_EQ_INT(f.lss, 0);
        CHECK_EQ_INT(f.tzc, 0);
        CHECK_EQ_INT(f.sk, 0);
        CHECK_EQ_INT(eczas_fields_to_unix(&f), 1723048590LL);
    }

    for (i = 0; i < ECZAS_VEC_A_COUNT; i++) {
        uint8_t out[12];
        eczas_time_fields_t f;
        int nerr = -99;
        eczas_frame_status_t st;

        memset(&f, 0x5A, sizeof f);
        st = eczas_frame_decode(ECZAS_VEC_A[i].bytes, out, &f, &nerr);
        CHECK_EQ_INT(st, ECZAS_FRAME_OK);
        CHECK_EQ_INT(nerr, 0);
        CHECK_EQ_INT(f.n3, ECZAS_VEC_A[i].n3);
        CHECK_EQ_INT(f.tz, 2);
        CHECK_EQ_INT(f.ls, 0);
        CHECK_EQ_INT(f.lss, 0);
        CHECK_EQ_INT(f.tzc, 0);
        CHECK_EQ_INT(f.sk, 0);
        expect_bytes("A out", out, ECZAS_VEC_A[i].bytes, 12);
        if (checks_failed)
            return check_summary("frame_decode_vectors");
    }

    CHECK_EQ_INT(ECZAS_VEC_B_COUNT, 4);
    for (i = 0; i < ECZAS_VEC_B_COUNT; i++) {
        uint8_t out[12];
        eczas_time_fields_t f;
        int nerr = -99;
        eczas_frame_status_t st;
        char label[64];

        memset(&f, 0x5A, sizeof f);
        st = eczas_frame_decode(ECZAS_VEC_B[i].in, out, &f, &nerr);
        CHECK_EQ_INT(st, B_STATUS[i]);
        if (ECZAS_VEC_B[i].has_out) {
            snprintf(label, sizeof label, "B[%d] out", i);
            expect_bytes(label, out, ECZAS_VEC_B[i].out, 12);
            CHECK_EQ_INT(f.n3, ECZAS_VEC_B[i].n3);
            CHECK_EQ_INT(f.tz, 2);
            if (i == 0)
                CHECK_EQ_INT(nerr, 1);
            if (i == 1) {
                CHECK_EQ_INT(nerr, 0);
                CHECK_EQ_INT(f.sk, 2);
            }
        }
        if (checks_failed)
            return check_summary("frame_decode_vectors");
    }

    {
        uint8_t foreign[12];
        uint8_t out[12];
        int nerr = 7;
        eczas_frame_status_t st;

        memcpy(foreign, ECZAS_VEC_A[0].bytes, 12);
        foreign[2] = 0x1F;
        st = eczas_frame_decode(foreign, out, NULL, &nerr);
        CHECK_EQ_INT(st, ECZAS_FRAME_NOT_TIME);
        CHECK_EQ_INT(nerr, 0);
    }

    return check_summary("frame_decode_vectors");
}
