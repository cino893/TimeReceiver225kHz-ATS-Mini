#include "eczas/dsp.h"

#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void eczas_fir_design_lowpass(float *h, int n, float fs_hz, float fc_hz)
{
    int gd;
    int k;
    double sum = 0.0;

    if (!h || n < 3 || (n & 1) == 0 || !(fs_hz > 0.0f) || !(fc_hz > 0.0f))
        return;

    gd = (n - 1) / 2;
    for (k = 0; k < n; k++) {
        double m = (double)k - (double)gd;
        double sinc;
        double w;

        if (m == 0.0)
            sinc = 2.0 * (double)fc_hz / (double)fs_hz;
        else
            sinc = sin(2.0 * M_PI * (double)fc_hz / (double)fs_hz * m) / (M_PI * m);
        w = 0.54 - 0.46 * cos(2.0 * M_PI * (double)k / (double)(n - 1));
        h[k] = (float)(sinc * w);
        sum += (double)h[k];
    }
    if (sum == 0.0)
        return;
    for (k = 0; k < n; k++)
        h[k] = (float)((double)h[k] / sum);
}

float eczas_fir_enbw_hz(const float *h, int n, float fs_hz)
{
    int k;
    double s1 = 0.0;
    double s2 = 0.0;

    if (!h || n < 1 || !(fs_hz > 0.0f))
        return fs_hz;
    for (k = 0; k < n; k++) {
        double a = (double)h[k];
        s1 += a;
        s2 += a * a;
    }
    if (s1 == 0.0)
        return fs_hz;
    return (float)((s2 / (s1 * s1)) * (double)fs_hz);
}

void eczas_nco_table(float *tab)
{
    int i;

    if (!tab)
        return;
    for (i = 0; i < ECZAS_NCO_TAB; i++) {
        double th = 2.0 * M_PI * (double)i / (double)ECZAS_NCO_TAB;
        tab[i] = (float)sin(th);
    }
}

void eczas_loop_coeff(float bl_hz, float zeta, eczas_loop_coeff_t *c)
{
    float wn;

    if (!c)
        return;
    if (!(bl_hz > 0.0f))
        bl_hz = 1.0f;
    if (!(zeta > 0.05f))
        zeta = 0.707f;
    /* B_L = wn/2 * (zeta + 1/(4*zeta)). */
    wn = 2.0f * bl_hz / (zeta + 1.0f / (4.0f * zeta));
    c->kp = 2.0f * zeta * wn;
    c->ki = wn * wn;
}
