#ifndef ECZAS_HOST_SYNTH_H
#define ECZAS_HOST_SYNTH_H

#include "truth.h"

#include <stddef.h>
#include <stdint.h>

/* Host synthesizer for the post-mixer PCSK-225 audio tone.
 *
 * Phase (plan §3.2): idle is bit "1" at 0 rad. Bit "0" is -D relative to
 * idle (D default 36°, distance between states is D). invert_phase flips
 * the sign of D. Bit k occupies [t0+20k ms, t0+20(k+1) ms). A bit that
 * differs from the previous one (bit -1 is idle "1") ramps linearly over
 * ramp_ms (default 19) and then holds. After the last bit the phase ramps
 * back to idle.
 *
 * A time frame's t0 is the UTC second of its timestamp. That second is
 * divisible by 3, and the encoded N matches unix = 946684800 + 3*N.
 * Frames are built only by eczas_frame_encode. A decoy is that frame with
 * byte 2 replaced by 0x1F (not a valid time frame). Optional 0x680C is 16
 * bits immediately before t0. At least 1 s of unmodulated carrier is kept
 * before each automatically scheduled frame.
 *
 * Signal: complex envelope at the phase above, then DSB (image added) or
 * SSB (image rejected), then a real tone at f_if, then int16.
 * CNR is nominal carrier power / AWGN power in 100 Hz. Positive clock_ppm
 * is a fast sample clock. Positive delay_us shifts the waveform and the
 * truth indices later. See truth.h for the sample-index formula.
 */

#define ECZAS_SYNTH_MAX_FLIPS 8
#define ECZAS_SYNTH_MAX_GAPS 4

typedef enum eczas_rx_model {
    ECZAS_RX_DSB = 0,
    ECZAS_RX_SSB = 1
} eczas_rx_model_t;

typedef enum eczas_slot_mode {
    ECZAS_SLOT_NONE = 0,          /* unmodulated carrier */
    ECZAS_SLOT_FIRST = 1,         /* one time frame, first eligible slot */
    ECZAS_SLOT_ALL_TIME = 2,      /* time frame in every eligible slot */
    ECZAS_SLOT_TIME_AND_DECOY = 3,/* :00 and :30 time, other slots 0x1F */
    ECZAS_SLOT_RANDOM = 4,        /* >=1 time frame per minute, rest decoys */
    ECZAS_SLOT_EXPLICIT = 5
} eczas_slot_mode_t;

typedef struct eczas_synth_err {
    int bad_crc;                  /* force a wrong CRC byte */
    int rs_errors;                /* how many RS nibbles to corrupt, 0..15 */
    int bit_slip;                 /* -1 none; else frame bit where a +10 ms slip starts */
    int n_flip;
    int flip_bits[ECZAS_SYNTH_MAX_FLIPS]; /* 0..95, MSB first */
} eczas_synth_err_t;

typedef struct eczas_synth_slot {
    int64_t t0_unix;              /* UTC second, divisible by 3 */
    int decoy;                    /* 0 time frame, 1 marker 0x1F */
    int override_fields;
    uint32_t n3;
    uint8_t tz, ls, lss, tzc, sk;
    eczas_synth_err_t err;
} eczas_synth_slot_t;

typedef struct eczas_synth_config {
    double fs;                    /* nominal sample rate, Hz */
    double f_if;                  /* Hz, default 988.7 */
    int64_t start_unix;
    double duration_s;
    double depth_deg;             /* positive magnitude, default 36 */
    double ramp_ms;               /* default 19 */
    int invert_phase;
    int awgn;                     /* non-zero: add AWGN at cnr_db */
    double cnr_db;
    double am_rms;                /* 0 off; coloured noise 100..4500 Hz */
    double dcc_db;                /* 0 off; slow swing down to -dcc_db */
    int image_on;                 /* DSB only; SSB ignores this */
    double image_dbc;             /* total image power vs nominal carrier */
    double freq_offset_hz;
    double freq_drift_hz_s;
    double clock_ppm;
    double delay_us;
    int preamble_680c;
    int leap;                     /* LS=1, LSS=0 on encoded frames */
    uint64_t seed;
    eczas_rx_model_t rx;
    eczas_slot_mode_t slots;
    uint8_t tz;                   /* default TZ0+2*TZ1 for automatic frames */
    int n_gaps;
    double gap_s0[ECZAS_SYNTH_MAX_GAPS]; /* transmitter seconds from start */
    double gap_s1[ECZAS_SYNTH_MAX_GAPS];
    const eczas_synth_slot_t *explicit_slots;
    int n_explicit;
    const eczas_synth_err_t *err_by_index; /* applied to automatic frames */
    int n_err;
} eczas_synth_config_t;

void eczas_synth_err_init(eczas_synth_err_t *e);
void eczas_synth_config_init(eczas_synth_config_t *cfg);

/* On success, *pcm is malloc'd (caller frees) and *truth is filled
 * (release with eczas_truth_free). truth must be zeroed (eczas_truth_init)
 * or already released; render frees it on entry. Returns 0, or -1 on
 * error (*pcm NULL, *truth empty).
 */
int eczas_synth_render(const eczas_synth_config_t *cfg,
                       int16_t **pcm, size_t *n,
                       eczas_truth_t *truth);

#endif
