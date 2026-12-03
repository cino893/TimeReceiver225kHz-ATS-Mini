#ifndef ECZAS_DEMOD_H
#define ECZAS_DEMOD_H

#include "eczas/config.h"
#include "eczas/dsp.h"

#include <stddef.h>
#include <stdint.h>

/* Streaming PCSK-225 demodulator (plan §4.3).
 *
 * No heap traffic after eczas_demod_init. The hot path is float; the sample
 * clock is int64_t. double is used only while designing filters and when a
 * frame's t0 is converted to Q16.
 *
 * Input samples are real int16 at fs_in = R*1000. The chain is a 5 Hz DC
 * block, a quadrature NCO, a 4th-order CIC down to 1 kHz and a linear-phase
 * FIR. Reported t0 is compensated for the CIC and FIR group delays.
 *
 * Carrier tracking is an FLL followed by a 2nd-order PLL and runs only in
 * idle (and during the initial pull-in). Preamble search correlates the
 * baseband phase with the 16-bit 0x5555 triangle at a 19 ms ramp and does
 * not assume the sign of D. After a candidate, the frame start is the
 * larger of 0x5555|0x60 and 0x5555|0x1F, and a 1/10/19 ms ramp bank is what
 * refine_t0 models. t0 stays the start of that ramp. Coherent bits are
 * max-log-MAP on a 2-state trellis (state = previous bit). The four branch
 * templates are that frame's ramp, passed through the same CIC as the
 * wide 1 kHz baseband the metric reads. The metric is
 * Re(sum x * exp(-j*phi_branch)) on that complex baseband, rotated by the
 * decision-directed phase reference. The 40 Hz eye is not the metric.
 * |LLR| is the chase margin. A frame is repaired only inside a budget of
 * four (chase flips + differential slips + RS symbols): at most three
 * flips of the weakest low-margin bits, and slips only at the weakest
 * toggle decisions. A flip or a slip is not stacked on three RS symbols.
 * Differential decisions are the fallback. Mode "both" emits
 * the coherent frame when it validates. Differential mode does the
 * same when the toggle search misses and the trajectory bytes are
 * already a time inside the budget, instead of dropping that frame.
 * A 0x60 frame that still fails is emitted unrepaired so the app can
 * print BAD_*.
 */

enum {
    ECZAS_DEMOD_COHERENT = 1,
    ECZAS_DEMOD_DIFFERENTIAL = 2,
    ECZAS_DEMOD_BOTH = 3
};

enum {
    ECZAS_DET_COHERENT = 0,
    ECZAS_DET_DIFFERENTIAL = 1
};

typedef struct eczas_demod_config {
    int fs_in;                 /* Hz, multiple of 1000, 1..ECZAS_R_MAX kHz */
    float f_if_hz;
    float acq_hz;              /* one-sided acquisition range around f_if */
    float lpf_hz;              /* FIR cutoff at the 1 kHz baseband rate */
    int mode;                  /* ECZAS_DEMOD_* */
} eczas_demod_config_t;

typedef struct eczas_demod_frame {
    uint8_t bytes[12];         /* decided on-air bytes */
    int64_t t0_q16;            /* input-sample index of the ramp start, * 65536 */
    float D_deg;               /* signed depth: phase(bit 0) - phase(bit 1) */
    float cnr_db;
    int detector;              /* ECZAS_DET_* */
    int foreign;               /* 1 when the marker is 0x1F (not a time frame) */
    int n_flip;                /* chase bit flips in the accepted repair; 0 if none */
    int n_slip;                /* differential slips in the accepted repair; 0 if none */
} eczas_demod_frame_t;

typedef struct eczas_demod_stats {
    float cnr_db;
    float phase_rms_deg;
    float f_if_hz;
    float adc_rms;
    int16_t adc_min;
    int16_t adc_max;
    int locked;                /* 1 once the PLL has pulled in */
    int64_t sample_q16;        /* input sample at the end of this 1 s block */
} eczas_demod_stats_t;

typedef void (*eczas_demod_on_dcd_fn)(void *user, int on, int64_t sample_q16);
typedef void (*eczas_demod_on_frame_fn)(void *user, const eczas_demod_frame_t *frame);
typedef void (*eczas_demod_on_stats_fn)(void *user, const eczas_demod_stats_t *stats);

#define ECZAS_DEMOD_PHASE_RING 4096
#define ECZAS_DEMOD_TMPL       (ECZAS_PREAMBLE_BITS * ECZAS_BIT_MS)
#define ECZAS_DEMOD_TMPL24     (24 * ECZAS_BIT_MS)
#define ECZAS_DEMOD_CANDS      48
#define ECZAS_DEMOD_LINE       16

/* One accepted frame on a fitted slot line. y is an input-sample index
 * on the demodulator grid and a 1 kHz baseband index on the decision line. */
typedef struct eczas_demod_pt {
    int slot;
    double y;
} eczas_demod_pt_t;

typedef struct eczas_ma {
    float buf[ECZAS_R_MAX];
    int pos;
    float sum;
} eczas_ma_t;

typedef struct eczas_demod {
    eczas_demod_config_t cfg;
    int R;
    float inv_fs;

    float dc_r;
    float dc_x1;
    float dc_y1;

    uint32_t nco_phase;
    uint32_t nco_step;
    float nco_tab[ECZAS_NCO_TAB];

    eczas_ma_t ma[2][4];
    int cic_count;
    int cic_resync;
    float cic_inv_r;
    float gd_cic;              /* input samples */
    float gd_fir;              /* baseband samples */

    float fir_h[ECZAS_LPF_TAPS];
    float fir_z[2][ECZAS_LPF_TAPS];
    int fir_pos;
    float fir_enbw_hz;
    /* Wider FIR used only to locate the preamble. The narrow LPF rounds
     * the triangle enough that its correlation peak wanders by more than
     * the 0.2 ms t0 budget. */
    float fir_hw[ECZAS_LPF_TAPS];
    float fir_zw[2][ECZAS_LPF_TAPS];
    int fir_pos_w;
    float phase_wide[ECZAS_DEMOD_PHASE_RING];
    float amp_wide[ECZAS_DEMOD_PHASE_RING]; /* modulus, same index as the metric */
    float obs_i[ECZAS_DEMOD_PHASE_RING];    /* complex baseband used by the trellis */
    float obs_q[ECZAS_DEMOD_PHASE_RING];

    float tmpl[ECZAS_DEMOD_TMPL];
    float tmpl_energy;
    /* Wide-FIR copies of the 16-bit preamble at ramps 1, 10 and 19 ms.
     * Scored once per candidate. Acquisition stays on tmpl (19 ms). */
    float tmpl_ramp[3][ECZAS_DEMOD_TMPL];
    float tmpl_ramp_e[3];
    /* Narrow-FIR 0x5555|0x60 and 0x5555|0x1F, both at a 19 ms ramp.
     * tmpl24 leads with idle. tmpl24_pre leads with bit 0, which is
     * how 0x680C ends, so the peak is not pulled by a phantom edge. */
    float tmpl24[2][ECZAS_DEMOD_TMPL24];
    float tmpl24_e[2];
    float tmpl24_pre[2][ECZAS_DEMOD_TMPL24];
    float tmpl24_pre_e[2];

    float phase_ring[ECZAS_DEMOD_PHASE_RING];
    int64_t bb_count;          /* FIR outputs produced */
    int64_t in_count;          /* input samples consumed */

    int track;                 /* 0 FLL, 1 PLL */
    int pll_ready;
    int pullin;
    float f_nco;
    float f_base;              /* integrator frequency, without the P kick */
    float f_avg;
    float pll_integ;
    float kp;
    float ki;
    float kp_wide;
    float ki_wide;
    float dd_kp;
    float dd_ki;
    float amp_avg;
    int fll_ok_run;
    int reacq;
    int phase_stuck;
    float prev_phase;
    int have_prev_phase;

    float drift_hz_s;
    float drift_f[40];
    float drift_t[40];
    int drift_n;
    int drift_i;
    int drift_timer;

    float cnr_i, cnr_q, cnr_p;
    float last_cnr_db;
    float ph_sum, ph_sum2;
    int cnr_n;
    int ph_n;
    float adc_sq;
    int adc_n;
    int16_t adc_min, adc_max;
    int64_t next_stats_in;

    int64_t blank_until_bb;

    struct {
        int used;
        float rho;
        double m0;             /* fractional bb index of template start */
        int chain;
    } cand[ECZAS_DEMOD_CANDS];
    int n_cand;
    int64_t cand_first_bb;
    int64_t cand_last_bb;
    /* Strongest peak of the current 16-bit burst, including candidates
     * dropped after the buffer fills. */
    double span_best_m;
    float span_rmax;
    float span_line_rho;
    int64_t span_best_bb;
    int64_t hold_bb;
    float rho_prev, rho_prev2;
    int rho_have;

    int frame_on;
    int frame_adj;             /* 24-bit retarget has run for this frame */
    double frame_m0;
    double frame_n0;
    int64_t frame_q16;
    float frame_D;
    int frame_ramp_ms;         /* 1, 10 or 19; refine_t0 models this edge */
    int frame_soft;            /* t0 came from the 24-bit score, not the 16-bit peak */
    float frame_phi_ref;
    float frame_dd_integ;
    float frame_f_freeze;
    double frame_m_freeze;
    float frame_drift;
    int freq_hold;
    float f_hold;
    int frame_dcd;
    int64_t frame_end_bb;
    int64_t frame_dcd_bb;

    /* Sample-index grid: n = epoch + slot * period, least squares over
     * the last <= 16 frames and <= 15 min. Period starts at 3*fs_in and
     * is clamped to ±300 ppm. Until three points are in the fit, reported
     * t0 is that frame's own refine_t0; after that it is the line at the
     * frame's slot. The frame is emitted when it ends, from this fit only,
     * so a later frame cannot move it and the split of the input cannot
     * change it. */
    int grid_n;
    double grid_epoch;
    double grid_period;
    eczas_demod_pt_t grid_pt[ECZAS_DEMOD_LINE];

    /* Same line in the 1 kHz domain. note_dec, dec_predict and the
     * candidate gate use it. A constant 3000 ms epoch walks off a
     * crystal that is tens of ppm off. */
    int dec_n;
    int dec_forced_slot;
    float dec_peak_rho;
    double dec_last_peak;
    double dec_epoch;
    double dec_period;
    eczas_demod_pt_t dec_pt[ECZAS_DEMOD_LINE];

    eczas_demod_on_dcd_fn on_dcd;
    eczas_demod_on_frame_fn on_frame;
    eczas_demod_on_stats_fn on_stats;
    void *user;
} eczas_demod_t;

void eczas_demod_config_init(eczas_demod_config_t *cfg);

/* 0 on success, -1 if cfg is unusable. */
int eczas_demod_init(eczas_demod_t *d, const eczas_demod_config_t *cfg,
                     eczas_demod_on_dcd_fn on_dcd,
                     eczas_demod_on_frame_fn on_frame,
                     eczas_demod_on_stats_fn on_stats,
                     void *user);

void eczas_demod_process(eczas_demod_t *d, const int16_t *x, size_t n);

#endif
