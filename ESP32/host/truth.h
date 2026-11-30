#ifndef ECZAS_HOST_TRUTH_H
#define ECZAS_HOST_TRUTH_H

#include <stddef.h>
#include <stdint.h>

/* JSON Lines truth file.
 *
 * {"kind":"meta", ...}
 * {"kind":"second","unix":N,"utc":"...Z","sample_q16":Q}
 * {"kind":"frame","unix":N,"utc":"...Z","t0_q16":Q,"type":"time"|"decoy",
 *  "bytes":"<24 hex>","preamble_680c":0|1,"leap":0|1,"errors":[...]}
 * {"kind":"gap","start_s":S,"end_s":E,"start_q16":Q,"end_q16":Q}
 *
 * sample_q16 / t0_q16 are round(sample_index * 65536).
 * Sample index of a transmitter instant t (seconds from start) is
 *   (t + delay_s) * fs * (1 + clock_ppm * 1e-6)
 * with positive clock_ppm meaning a fast sample clock.
 * Decoy bytes are an encoded time frame with byte 2 replaced by 0x1F.
 * They are not claimed to be valid time frames.
 */

#define ECZAS_TRUTH_TIME 0
#define ECZAS_TRUTH_DECOY 1
#define ECZAS_TRUTH_MAX_ERR 8

typedef struct eczas_truth_frame {
    int64_t t0_q16;
    int64_t unix_sec;
    uint8_t bytes[12];
    int type;
    int preamble_680c;
    int leap;
    int n_err;
    char err[ECZAS_TRUTH_MAX_ERR][24];
} eczas_truth_frame_t;

typedef struct eczas_truth_second {
    int64_t unix_sec;
    int64_t sample_q16;
} eczas_truth_second_t;

typedef struct eczas_truth_gap {
    double start_s;
    double end_s;
    int64_t start_q16;
    int64_t end_q16;
} eczas_truth_gap_t;

typedef struct eczas_truth_meta {
    double fs;
    double f_if;
    int64_t start_unix;
    double duration_s;
    uint64_t seed;
    double clock_ppm;
    double delay_us;
    double depth_deg;
    double ramp_ms;
    int invert_phase;
    int rx_ssb; /* 0 = dsb, 1 = ssb */
} eczas_truth_meta_t;

typedef struct eczas_truth {
    eczas_truth_meta_t meta;
    eczas_truth_frame_t *frames;
    size_t n_frames;
    eczas_truth_second_t *seconds;
    size_t n_seconds;
    eczas_truth_gap_t *gaps;
    size_t n_gaps;
} eczas_truth_t;

void eczas_truth_init(eczas_truth_t *t);
void eczas_truth_free(eczas_truth_t *t);
int eczas_truth_write(const eczas_truth_t *t, const char *path);

#endif
