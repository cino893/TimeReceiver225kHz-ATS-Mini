#ifndef ECZAS_DSP_H
#define ECZAS_DSP_H

#include "eczas/config.h"

#include <stdint.h>

/* Init-time helpers. The per-sample loops live in demod.c so they inline. */

#define ECZAS_DSP_FIR_MAX ECZAS_LPF_TAPS

/* Hamming-windowed sinc, unity DC gain, symmetric, length n (odd). */
void eczas_fir_design_lowpass(float *h, int n, float fs_hz, float fc_hz);

/* Two-sided equivalent noise bandwidth of h at sample rate fs_hz. */
float eczas_fir_enbw_hz(const float *h, int n, float fs_hz);

/* Full-circle sine table, ECZAS_NCO_TAB entries. */
#define ECZAS_NCO_TAB 1024
void eczas_nco_table(float *tab);

/* 2nd-order PLL: w_rad_s = integ + Kp*err, integ += Ki*err*T.
 * phase detector in radians, NCO frequency in rad/s.
 */
typedef struct eczas_loop_coeff {
    float kp;
    float ki;
} eczas_loop_coeff_t;

void eczas_loop_coeff(float bl_hz, float zeta, eczas_loop_coeff_t *c);

#endif
