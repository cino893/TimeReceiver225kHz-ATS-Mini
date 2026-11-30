#include "check.h"
#include "eczas/frame.h"
#include "vectors/frames.h"

#include <stdio.h>
#include <string.h>

static void expect_bytes(const char *what, const uint8_t *got, const uint8_t *exp)
{
    if (memcmp(got, exp, 12) != 0) {
        int i;
        fprintf(stderr, "FAIL %s\n got:", what);
        for (i = 0; i < 12; i++)
            fprintf(stderr, " %02X", got[i]);
        fprintf(stderr, "\n exp:");
        for (i = 0; i < 12; i++)
            fprintf(stderr, " %02X", exp[i]);
        fprintf(stderr, "\n");
        checks_failed++;
    }
    checks_run++;
}

int main(void)
{
    int i;

    CHECK_EQ_INT(ECZAS_VEC_A_COUNT, 34);
    for (i = 0; i < ECZAS_VEC_A_COUNT; i++) {
        eczas_time_fields_t f;
        uint8_t out[12];
        char label[64];

        memset(&f, 0, sizeof f);
        f.n3 = ECZAS_VEC_A[i].n3;
        f.tz = 2;
        eczas_frame_encode(&f, out);
        snprintf(label, sizeof label, "encode A[%d]", i);
        expect_bytes(label, out, ECZAS_VEC_A[i].bytes);
        if (checks_failed)
            return check_summary("frame_encode_vectors");
    }

    CHECK_EQ_INT(ECZAS_VEC_C_COUNT, 5);
    for (i = 0; i < ECZAS_VEC_C_COUNT; i++) {
        eczas_time_fields_t f;
        uint8_t out[12];
        int64_t unix_utc = ECZAS_VEC_C[i].unix_utc;
        int64_t delta = unix_utc - (int64_t)ECZAS_UNIX_EPOCH;
        char label[64];

        CHECK_EQ_INT(delta % 3, 0);
        memset(&f, 0, sizeof f);
        f.n3 = (uint32_t)(delta / 3);
        f.tz = ECZAS_VEC_C[i].tz;
        f.ls = ECZAS_VEC_C[i].ls;
        f.lss = ECZAS_VEC_C[i].lss;
        f.tzc = ECZAS_VEC_C[i].tzc;
        f.sk = ECZAS_VEC_C[i].sk;
        CHECK_EQ_INT(eczas_fields_to_unix(&f), unix_utc);
        eczas_frame_encode(&f, out);
        snprintf(label, sizeof label, "encode C[%d]", i);
        expect_bytes(label, out, ECZAS_VEC_C[i].bytes);
        if (checks_failed)
            return check_summary("frame_encode_vectors");
    }

    return check_summary("frame_encode_vectors");
}
