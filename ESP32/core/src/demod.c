#include "eczas/demod.h"

#include "eczas/dsp.h"
#include "eczas/frame.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum {
    TR_FLL = 0,
    TR_PLL = 1
};

static float wrapf(float a)
{
    const float pi = (float)M_PI;
    const float twopi = 2.0f * (float)M_PI;

    while (a > pi)
        a -= twopi;
    while (a < -pi)
        a += twopi;
    return a;
}

static int preamble_bit(int k)
{
    return (0x5555 >> (15 - k)) & 1;
}

/* Bits fixed in every time frame and every decoy. The marker is not
 * among them: it is 0x60 or 0x1F. Returns -1 when the bit carries data. */
static int known_bit(int k)
{
    if (k < ECZAS_PREAMBLE_BITS)
        return preamble_bit(k);
    /* Byte 3 is 0xA0 | data: the 101 entry. */
    if (k == 24 || k == 26)
        return 1;
    if (k == 25)
        return 0;
    return -1;
}

static void bits_to_bytes(const uint8_t bits[ECZAS_FRAME_BITS], uint8_t out[12])
{
    int k;

    memset(out, 0, 12);
    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        if (bits[k])
            out[k >> 3] = (uint8_t)(out[k >> 3] | (uint8_t)(1u << (7 - (k & 7))));
    }
}

static void set_freq(eczas_demod_t *d, float f_hz)
{
    float lo = d->cfg.f_if_hz - d->cfg.acq_hz;
    float hi = d->cfg.f_if_hz + d->cfg.acq_hz;
    float cycles;
    float step;

    if (f_hz < lo)
        f_hz = lo;
    if (f_hz > hi)
        f_hz = hi;
    d->f_nco = f_hz;
    cycles = f_hz * d->inv_fs;
    step = cycles * 4294967296.0f;
    if (step < 0.0f)
        step = 0.0f;
    d->nco_step = (uint32_t)(step + 0.5f);
}

static float nco_sin(const eczas_demod_t *d, uint32_t ph)
{
    uint32_t i = ph >> 22;
    uint32_t f = (ph >> 14) & 255u;
    float a = d->nco_tab[i & (ECZAS_NCO_TAB - 1)];
    float b = d->nco_tab[(i + 1u) & (ECZAS_NCO_TAB - 1)];

    return a + (b - a) * ((float)f * (1.0f / 256.0f));
}

static float ma_push(eczas_ma_t *m, float x, int R)
{
    float old = m->buf[m->pos];

    m->buf[m->pos] = x;
    m->pos++;
    if (m->pos >= R)
        m->pos = 0;
    m->sum += x - old;
    return m->sum;
}

static void ma_resync(eczas_ma_t *m, int R)
{
    float s = 0.0f;
    int i;

    for (i = 0; i < R; i++)
        s += m->buf[i];
    m->sum = s;
}

static void fir_push(eczas_demod_t *d, float xi, float xq, float *yi, float *yq)
{
    int n = ECZAS_LPF_TAPS;
    int p;
    int k;
    float si = 0.0f;
    float sq = 0.0f;

    d->fir_z[0][d->fir_pos] = xi;
    d->fir_z[1][d->fir_pos] = xq;
    p = d->fir_pos;
    for (k = 0; k < n; k++) {
        float h = d->fir_h[k];
        si += h * d->fir_z[0][p];
        sq += h * d->fir_z[1][p];
        if (--p < 0)
            p = n - 1;
    }
    d->fir_pos++;
    if (d->fir_pos >= n)
        d->fir_pos = 0;
    *yi = si;
    *yq = sq;
}

static void fir_push_w(eczas_demod_t *d, float xi, float xq, float *yi, float *yq)
{
    int n = ECZAS_LPF_TAPS;
    int p;
    int k;
    float si = 0.0f;
    float sq = 0.0f;

    d->fir_zw[0][d->fir_pos_w] = xi;
    d->fir_zw[1][d->fir_pos_w] = xq;
    p = d->fir_pos_w;
    for (k = 0; k < n; k++) {
        float h = d->fir_hw[k];
        si += h * d->fir_zw[0][p];
        sq += h * d->fir_zw[1][p];
        if (--p < 0)
            p = n - 1;
    }
    d->fir_pos_w++;
    if (d->fir_pos_w >= n)
        d->fir_pos_w = 0;
    *yi = si;
    *yq = sq;
}

/* Signal time, in input samples, represented by FIR output index m. */
static double m_to_n(const eczas_demod_t *d, double m)
{
    return (m - (double)d->gd_fir + 1.0) * (double)d->R
        - 1.0 - (double)d->gd_cic;
}

static float phase_wide_at(const eczas_demod_t *d, double m)
{
    int64_t i;
    float frac;
    float a, b, dp;
    const int mask = ECZAS_DEMOD_PHASE_RING - 1;

    if (m < 0.0)
        m = 0.0;
    i = (int64_t)m;
    frac = (float)(m - (double)i);
    a = d->phase_wide[(int)(i & mask)];
    b = d->phase_wide[(int)((i + 1) & mask)];
    dp = wrapf(b - a);
    return a + frac * dp;
}

static float amp_wide_at(const eczas_demod_t *d, double m)
{
    int64_t i;
    float frac;
    float a, b;
    const int mask = ECZAS_DEMOD_PHASE_RING - 1;

    if (m < 0.0)
        m = 0.0;
    i = (int64_t)m;
    frac = (float)(m - (double)i);
    a = d->amp_wide[(int)(i & mask)];
    b = d->amp_wide[(int)((i + 1) & mask)];
    return a + frac * (b - a);
}

static void obs_at(const eczas_demod_t *d, double m, float *i_out, float *q_out)
{
    int64_t k;
    float frac;
    float ai, bi, aq, bq;
    const int mask = ECZAS_DEMOD_PHASE_RING - 1;

    if (m < 0.0)
        m = 0.0;
    k = (int64_t)m;
    frac = (float)(m - (double)k);
    ai = d->obs_i[(int)(k & mask)];
    bi = d->obs_i[(int)((k + 1) & mask)];
    aq = d->obs_q[(int)(k & mask)];
    bq = d->obs_q[(int)((k + 1) & mask)];
    *i_out = ai + frac * (bi - ai);
    *q_out = aq + frac * (bq - aq);
}

static float phase_at(const eczas_demod_t *d, double m)
{
    int64_t i;
    float frac;
    float a, b, dp;
    const int mask = ECZAS_DEMOD_PHASE_RING - 1;

    if (m < 0.0)
        m = 0.0;
    i = (int64_t)m;
    frac = (float)(m - (double)i);
    a = d->phase_ring[(int)(i & mask)];
    b = d->phase_ring[(int)((i + 1) & mask)];
    dp = wrapf(b - a);
    return a + frac * dp;
}

static void load_window(const eczas_demod_t *d, double m0, float *w, int n)
{
    int i;
    float prev = phase_at(d, m0);

    w[0] = prev;
    for (i = 1; i < n; i++) {
        float raw = phase_at(d, m0 + (double)i);
        float acc = w[i - 1] + wrapf(raw - prev);
        prev = raw;
        w[i] = acc;
    }
}

static float norm_corr(const float *w, const float *tmpl, float energy, int n)
{
    int i;
    float mean = 0.0f;
    float num = 0.0f;
    float ex = 0.0f;
    float den;

    for (i = 0; i < n; i++)
        mean += w[i];
    mean /= (float)n;
    for (i = 0; i < n; i++) {
        float a = w[i] - mean;
        num += a * tmpl[i];
        ex += a * a;
    }
    den = ex * energy;
    if (!(den > 1.0e-12f))
        return 0.0f;
    return num / sqrtf(den);
}

static void estimate_depth(const eczas_demod_t *d, double m0, float *D, float *phi_ref);

/* Where in the bit the narrow 40 Hz filter still has an open eye.
 * A 19 ms edge has only settled at the end of the bit. A 1 ms edge is
 * centered on the bit start, so 19.5 ms is already the next transition
 * and the middle of the bit is the sample that decides. */
static double bit_phase_ms(const eczas_demod_t *d)
{
    if (d->frame_ramp_ms == 1)
        return 10.0;
    if (d->frame_ramp_ms == 10)
        return 15.0;
    return 19.5;
}

static float corr_at(const eczas_demod_t *d, double m0)
{
    float w[ECZAS_DEMOD_TMPL];

    load_window(d, m0, w, ECZAS_DEMOD_TMPL);
    return norm_corr(w, d->tmpl, d->tmpl_energy, ECZAS_DEMOD_TMPL);
}

static void estimate_depth(const eczas_demod_t *d, double m0, float *D, float *phi_ref)
{
    int k;
    float s0 = 0.0f;
    float s1 = 0.0f;
    int n0 = 0;
    int n1 = 0;

    for (k = 2; k < ECZAS_PREAMBLE_BITS; k++) {
        float p = phase_at(d, m0 + 20.0 * (double)k + bit_phase_ms(d));
        if ((k & 1) == 0) {
            s0 += p;
            n0++;
        } else {
            s1 += p;
            n1++;
        }
    }
    if (n0)
        s0 /= (float)n0;
    if (n1)
        s1 /= (float)n1;
    *D = wrapf(s0 - s1);
    *phi_ref = s1;
    if (fabsf(*D) < 0.25f)
        *D = (*D < 0.0f) ? -0.63f : 0.63f;
}

static int is_foreign(const uint8_t b[12])
{
    return b[0] == 0x55 && b[1] == 0x55 && b[2] == 0x1F;
}

enum {
    REPAIR_NONE = 0,
    REPAIR_TIME = 1,
    REPAIR_FOREIGN = 2,
    REPAIR_BUDGET = 4,
    CHASE_WEAK_MAX = 8,
    CHASE_UNPROT_MAX = 5,
    CHASE_RS_MAX = 3,
    CHASE_FLIP_MAX = 3,
    SLIP_WEAK_MAX = 4
};

_Static_assert(CHASE_FLIP_MAX == 3, "chase tries at most three flips");
_Static_assert(CHASE_WEAK_MAX == 8, "chase keeps at most eight weak bits");
_Static_assert(CHASE_UNPROT_MAX + CHASE_RS_MAX == CHASE_WEAK_MAX,
               "unprotected slots plus codeword slots are the eight");
_Static_assert(SLIP_WEAK_MAX == 4, "slips use at most four toggle decisions");
_Static_assert(REPAIR_BUDGET == 4, "flips + slips + RS symbols stay within 4");

/* Channel bytes are a time frame only when the codec accepts them and the
 * corrections that produced them stay inside the budget. n_fix is the
 * chase flips plus the differential slips. The SK1 retry inside the codec
 * is not a chase flip. rs_nerr < 0 (uncorrectable) never passes. */
static int time_within_budget(const uint8_t b[12], int n_fix)
{
    uint8_t out[12];
    eczas_time_fields_t f;
    int nerr = 0;
    eczas_frame_status_t st;

    st = eczas_frame_decode(b, out, &f, &nerr);
    if (st != ECZAS_FRAME_OK && st != ECZAS_FRAME_OK_RS && st != ECZAS_FRAME_OK_SK1)
        return 0;
    if (nerr < 0)
        return 0;
    /* A flip or a slip stacked on a full t=3 correction is how a noise
     * frame lands on some codeword. A real frame that also needs the
     * marker or the CRC fixed still has that second soft bit, so the
     * pair search can take it and leave RS two symbols. */
    if (n_fix > 0 && nerr > 2)
        return 0;
    return n_fix + nerr <= REPAIR_BUDGET;
}

static float median_margin(const float *m, int begin, int end)
{
    float tmp[ECZAS_FRAME_BITS];
    int n = 0;
    int i, j;

    for (i = begin; i < end && n < ECZAS_FRAME_BITS; i++)
        tmp[n++] = m[i];
    for (i = 1; i < n; i++) {
        float x = tmp[i];
        j = i;
        while (j > 0 && tmp[j - 1] > x) {
            tmp[j] = tmp[j - 1];
            j--;
        }
        tmp[j] = x;
    }
    if (n <= 0)
        return 0.0f;
    return tmp[n / 2];
}

/* A bit is unreliable when it is weaker than a typical bit of this frame
 * and still below an absolute fence scaled by |D|. cap is that fence.
 * frac is the fraction of the median used as the fence before the cap. */
static float candidate_thresh(const float *m, int begin, int end, float cap, float frac)
{
    float t = frac * median_margin(m, begin, end);

    if (!(t < cap))
        t = cap;
    if (t < 0.0f)
        t = 0.0f;
    return t;
}

/* Keep the smallest margins that fall below thresh, at most cap of them. */
static void keep_smallest(int *idx, float *mv, int *n, int cap, float thresh,
                          int bit, float m)
{
    int i, worst;

    if (!(m < thresh))
        return;
    if (*n < cap) {
        idx[*n] = bit;
        mv[*n] = m;
        (*n)++;
        return;
    }
    worst = 0;
    for (i = 1; i < *n; i++) {
        if (mv[i] > mv[worst])
            worst = i;
    }
    if (m < mv[worst]) {
        idx[worst] = bit;
        mv[worst] = m;
    }
}

static void sort_by_margin(int *idx, float *mv, int n)
{
    int i, j;

    for (i = 1; i < n; i++) {
        int ib = idx[i];
        float mb = mv[i];
        j = i;
        while (j > 0 && mv[j - 1] > mb) {
            mv[j] = mv[j - 1];
            idx[j] = idx[j - 1];
            j--;
        }
        mv[j] = mb;
        idx[j] = ib;
    }
}

/* Flip up to three of at most eight bits whose margin is below the frame
 * threshold. Five of the eight are the weakest bits RS does not cover
 * (marker, static entry, CRC) and three are the weakest codeword bits.
 * SK1 is left to the codec. Sync bits stay put. Returns REPAIR_TIME,
 * REPAIR_FOREIGN (raw 0x1F, no flips), or REPAIR_NONE. On NONE, bits and
 * bytes are restored to the detector output. */
static int chase(uint8_t bits[ECZAS_FRAME_BITS], const float margin[ECZAS_FRAME_BITS],
                 uint8_t bytes[12], float depth, int *n_flip)
{
    uint8_t orig[ECZAS_FRAME_BITS];
    int idx[CHASE_WEAK_MAX];
    float mv[CHASE_WEAK_MAX];
    int nweak = 0;
    int i, j, c, k;
    int iu[CHASE_UNPROT_MAX], ir[CHASE_RS_MAX];
    float mu[CHASE_UNPROT_MAX], mr[CHASE_RS_MAX];
    int nu = 0, nr = 0;
    /* RS repairs data and parity nibbles. It does not see the marker,
     * the 101 entry, or the CRC, so a moderately soft bit there blocks
     * the frame while softer data bits would use up the eight slots.
     * Five slots are the weakest of those unprotected bits, three are
     * the weakest codeword bits. SK1 is left to the codec's own retry. */
    float thresh = candidate_thresh(margin, ECZAS_PREAMBLE_BITS, ECZAS_FRAME_BITS,
                                    0.70f * depth, 0.65f);

    *n_flip = 0;
    memcpy(orig, bits, sizeof orig);
    bits_to_bytes(bits, bytes);
    if (is_foreign(bytes))
        return REPAIR_FOREIGN;
    if (time_within_budget(bytes, 0))
        return REPAIR_TIME;

    for (k = ECZAS_PREAMBLE_BITS; k < ECZAS_FRAME_BITS; k++) {
        int unprot = (k <= 26) || (k >= 88);
        int in_rs = (k >= 27 && k <= 62) || (k >= 64 && k <= 87);
        if (unprot)
            keep_smallest(iu, mu, &nu, CHASE_UNPROT_MAX, thresh, k, margin[k]);
        else if (in_rs)
            keep_smallest(ir, mr, &nr, CHASE_RS_MAX, thresh, k, margin[k]);
    }
    for (k = 0; k < nu; k++) {
        idx[nweak] = iu[k];
        mv[nweak] = mu[k];
        nweak++;
    }
    for (k = 0; k < nr; k++) {
        idx[nweak] = ir[k];
        mv[nweak] = mr[k];
        nweak++;
    }
    sort_by_margin(idx, mv, nweak);

    for (i = 0; i < nweak; i++) {
        memcpy(bits, orig, sizeof orig);
        bits[idx[i]] = (uint8_t)(1u - bits[idx[i]]);
        bits_to_bytes(bits, bytes);
        if (time_within_budget(bytes, 1)) {
            *n_flip = 1;
            return REPAIR_TIME;
        }
    }
    for (i = 0; i < nweak; i++) {
        for (j = i + 1; j < nweak; j++) {
            memcpy(bits, orig, sizeof orig);
            bits[idx[i]] = (uint8_t)(1u - bits[idx[i]]);
            bits[idx[j]] = (uint8_t)(1u - bits[idx[j]]);
            bits_to_bytes(bits, bytes);
            if (time_within_budget(bytes, 2)) {
                *n_flip = 2;
                return REPAIR_TIME;
            }
        }
    }
    for (i = 0; i < nweak; i++) {
        for (j = i + 1; j < nweak; j++) {
            for (c = j + 1; c < nweak; c++) {
                memcpy(bits, orig, sizeof orig);
                bits[idx[i]] = (uint8_t)(1u - bits[idx[i]]);
                bits[idx[j]] = (uint8_t)(1u - bits[idx[j]]);
                bits[idx[c]] = (uint8_t)(1u - bits[idx[c]]);
                bits_to_bytes(bits, bytes);
                if (time_within_budget(bytes, 3)) {
                    *n_flip = 3;
                    return REPAIR_TIME;
                }
            }
        }
    }
    memcpy(bits, orig, sizeof orig);
    bits_to_bytes(bits, bytes);
    return REPAIR_NONE;
}

/* Complex CIC output of one ramp, at the same instants obs[] holds.
 * Ideal exp(j*phi) at the input rate, four moving averages, then the
 * sample whose centre is t0 + s ms. Unit-phase templates miss the smear
 * of a 1 ms edge and a little of a 19 ms edge. */
static void cic_branch(const eczas_demod_t *d, float p_from, float p_to,
                       int ramp_ms, float *tc, float *ts)
{
    enum { LEAD_MS = 30, TAIL_MS = 8, OUT_MAX = LEAD_MS + ECZAS_BIT_MS + TAIL_MS + 2 };
    eczas_ma_t mi[4], mq[4];
    float oi[OUT_MAX], oq[OUT_MAX];
    int R = d->R;
    int n0 = LEAD_MS * R;
    int n_in = (LEAD_MS + ECZAS_BIT_MS + TAIL_MS) * R;
    int n_out = 0;
    int n, st, s;
    float inv = d->cic_inv_r;

    memset(mi, 0, sizeof mi);
    memset(mq, 0, sizeof mq);
    for (n = 0; n < n_in; n++) {
        double t_ms = ((double)n - (double)n0) / (double)R;
        float ph, x, y;

        if (t_ms < 0.0)
            ph = p_from;
        else if (t_ms < (double)ramp_ms && p_from != p_to)
            ph = p_from + (p_to - p_from) * (float)(t_ms / (double)ramp_ms);
        else
            ph = p_to;
        x = cosf(ph);
        y = sinf(ph);
        for (st = 0; st < 4; st++) {
            x = ma_push(&mi[st], x, R) * inv;
            y = ma_push(&mq[st], y, R) * inv;
        }
        if (((n + 1) % R) == 0 && n_out < OUT_MAX) {
            oi[n_out] = x;
            oq[n_out] = y;
            n_out++;
        }
    }
    for (s = 0; s < ECZAS_BIT_MS; s++) {
        double mc = ((double)n0 + (double)s * (double)R + 1.0 + (double)d->gd_cic)
            / (double)R - 1.0;
        int i0 = (int)mc;
        float frac = (float)(mc - (double)i0);
        if (i0 < 0)
            i0 = 0;
        if (i0 >= n_out - 1)
            i0 = n_out - 2;
        tc[s] = oi[i0] + frac * (oi[i0 + 1] - oi[i0]);
        ts[s] = oq[i0] + frac * (oq[i0 + 1] - oq[i0]);
    }
}

/* tc/ts are the branch waveform. Index is prev*2+curr.
 * Depth is the nominal ±36° with the sign already measured: the 40 Hz
 * eye is smaller than the wideband swing, and a template built from that
 * collapsed depth loses the trajectory. */
static void build_branches(const eczas_demod_t *d, float tc[4][ECZAS_BIT_MS],
                           float ts[4][ECZAS_BIT_MS])
{
    float depth = (d->frame_D < 0.0f) ? -0.62832f : 0.62832f;
    int ramp = d->frame_ramp_ms;
    int prev, curr;

    if (ramp != 1 && ramp != 10 && ramp != 19)
        ramp = 19;
    for (prev = 0; prev < 2; prev++) {
        for (curr = 0; curr < 2; curr++) {
            float p0 = prev ? 0.0f : depth;
            float p1 = curr ? 0.0f : depth;
            int idx = prev * 2 + curr;

            cic_branch(d, p0, p1, ramp, tc[idx], ts[idx]);
        }
    }
}

static double frame_scale(const eczas_demod_t *d)
{
    if (d->dec_n >= 2 && d->dec_period > 1.0)
        return d->dec_period / 3000.0;
    return 1.0;
}

/* Re and Im of sum x * exp(-j*phi_ref) * exp(-j*phi_branch) over one bit.
 * x is the complex 1 kHz CIC baseband, the wide path before the 40 Hz eye. */
static void bit_corr(const eczas_demod_t *d, int k, double scale, float phi_ref,
                     const float *tc, const float *ts, float *re, float *im)
{
    float cr = cosf(phi_ref);
    float sr = sinf(phi_ref);
    float r = 0.0f;
    float iq = 0.0f;
    int s;

    for (s = 0; s < ECZAS_BIT_MS; s++) {
        double m = d->frame_m0 + ((double)k * (double)ECZAS_BIT_MS + (double)s) * scale;
        float oi, oq, ir, qr;

        obs_at(d, m, &oi, &oq);
        /* (I+jQ) * exp(-j*phi_ref) */
        ir = oi * cr + oq * sr;
        qr = oq * cr - oi * sr;
        r += ir * tc[s] + qr * ts[s];
        iq += qr * tc[s] - ir * ts[s];
    }
    *re = r;
    *im = iq;
}

/* Second-order decision-directed loop. freq holds a residual hertz so the
 * phase does not lag a constant offset; a large angle (wrong template)
 * does not walk the frequency. Shift stays inside ±1.5 rad of the
 * preamble reference. When decide is set, payload bits are the causal
 * branch choice; otherwise bits[] is already filled. Known bits stay
 * forced either way. */
static float track_phi(const eczas_demod_t *d, double scale,
                       const float tc[4][ECZAS_BIT_MS], const float ts[4][ECZAS_BIT_MS],
                       uint8_t bits[ECZAS_FRAME_BITS], float phi_out[ECZAS_FRAME_BITS],
                       int decide)
{
    float pref0 = d->frame_phi_ref;
    float shift = 0.0f;
    float freq = 0.0f;
    int prev;
    int k;

    {
        float re0, re1, im;
        int b0 = preamble_bit(0);

        bit_corr(d, 0, scale, pref0, tc[b0], ts[b0], &re0, &im);
        bit_corr(d, 0, scale, pref0, tc[2 + b0], ts[2 + b0], &re1, &im);
        prev = (re1 >= re0) ? 1 : 0;
    }
    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        float phi = wrapf(pref0 + shift);
        float re, im, err;
        int bit;
        int idx;

        phi_out[k] = phi;
        {
            int kb = known_bit(k);
            if (kb >= 0 || !decide)
                bit = (kb >= 0) ? kb : (int)bits[k];
            else {
                float r0, r1, i0;

                bit_corr(d, k, scale, phi, tc[prev * 2], ts[prev * 2], &r0, &i0);
                bit_corr(d, k, scale, phi, tc[prev * 2 + 1], ts[prev * 2 + 1], &r1, &i0);
                bit = (r1 >= r0) ? 1 : 0;
            }
        }
        bits[k] = (uint8_t)bit;
        idx = prev * 2 + bit;
        bit_corr(d, k, scale, phi, tc[idx], ts[idx], &re, &im);
        if (re * re + im * im > 1.0e-20f)
            err = atan2f(im, re);
        else
            err = 0.0f;
        if (err > 1.2f)
            err = 1.2f;
        if (err < -1.2f)
            err = -1.2f;
        if (fabsf(err) < 0.45f)
            freq += 0.01f * err;
        if (freq > 0.08f)
            freq = 0.08f;
        if (freq < -0.08f)
            freq = -0.08f;
        shift += freq + 0.20f * err;
        if (shift > 1.5f)
            shift = 1.5f;
        if (shift < -1.5f)
            shift = -1.5f;
        prev = bit;
    }
    return shift;
}

/* Forward Viterbi. Each state keeps its own decision-directed phase, so a
 * rejected branch cannot walk the reference used by the survivor. */
static void viterbi_psp(const eczas_demod_t *d, double scale,
                        const float tc[4][ECZAS_BIT_MS], const float ts[4][ECZAS_BIT_MS],
                        uint8_t bits[ECZAS_FRAME_BITS])
{
    const float neg = -1.0e30f;
    float metric[2];
    float shift[2];
    float freq[2];
    float metric_n[2];
    float shift_n[2];
    float freq_n[2];
    uint8_t path[2][ECZAS_FRAME_BITS];
    uint8_t path_n[2][ECZAS_FRAME_BITS];
    float pref0 = d->frame_phi_ref;
    int k, prev, curr;

    metric[0] = 0.0f;
    metric[1] = 0.0f;
    shift[0] = 0.0f;
    shift[1] = 0.0f;
    freq[0] = 0.0f;
    freq[1] = 0.0f;
    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        int forced = known_bit(k);

        for (curr = 0; curr < 2; curr++) {
            float best = neg;
            int best_prev = 0;
            float best_shift = 0.0f;
            float best_freq = 0.0f;

            metric_n[curr] = neg;
            shift_n[curr] = 0.0f;
            freq_n[curr] = 0.0f;
            if (forced >= 0 && curr != forced)
                continue;
            for (prev = 0; prev < 2; prev++) {
                float phi = wrapf(pref0 + shift[prev]);
                float re, im, err, ns, nf, cand;
                int idx = prev * 2 + curr;

                if (metric[prev] <= neg * 0.5f)
                    continue;
                bit_corr(d, k, scale, phi, tc[idx], ts[idx], &re, &im);
                cand = metric[prev] + re;
                if (!(cand > best))
                    continue;
                best = cand;
                best_prev = prev;
                if (re * re + im * im > 1.0e-20f)
                    err = atan2f(im, re);
                else
                    err = 0.0f;
                if (err > 1.2f)
                    err = 1.2f;
                if (err < -1.2f)
                    err = -1.2f;
                nf = freq[prev];
                if (fabsf(err) < 0.45f)
                    nf += 0.01f * err;
                if (nf > 0.08f)
                    nf = 0.08f;
                if (nf < -0.08f)
                    nf = -0.08f;
                ns = shift[prev] + nf + 0.20f * err;
                if (ns > 1.5f)
                    ns = 1.5f;
                if (ns < -1.5f)
                    ns = -1.5f;
                best_shift = ns;
                best_freq = nf;
            }
            if (!(best > neg * 0.5f))
                continue;
            metric_n[curr] = best;
            shift_n[curr] = best_shift;
            freq_n[curr] = best_freq;
            if (k > 0)
                memcpy(path_n[curr], path[best_prev], (size_t)k);
            path_n[curr][k] = (uint8_t)curr;
        }
        memcpy(metric, metric_n, sizeof metric);
        memcpy(shift, shift_n, sizeof shift);
        memcpy(freq, freq_n, sizeof freq);
        memcpy(path, path_n, sizeof path);
    }
    {
        int win = (metric[1] >= metric[0]) ? 1 : 0;

        memcpy(bits, path[win], ECZAS_FRAME_BITS);
    }
    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        int kb = known_bit(k);
        if (kb >= 0)
            bits[k] = (uint8_t)kb;
    }
}

/* max-log-MAP. gamma is the branch correlation. Preamble bits are forced.
 * llr > 0 votes for bit 1. */
static void map_bits(const eczas_demod_t *d, double scale,
                     const float tc[4][ECZAS_BIT_MS], const float ts[4][ECZAS_BIT_MS],
                     const float phi_ref[ECZAS_FRAME_BITS],
                     uint8_t bits[ECZAS_FRAME_BITS], float llr[ECZAS_FRAME_BITS])
{
    const float neg = -1.0e30f;
    float alpha[ECZAS_FRAME_BITS + 1][2];
    float beta[ECZAS_FRAME_BITS + 1][2];
    float gamma[ECZAS_FRAME_BITS][2][2];
    int k, prev, curr;

    alpha[0][0] = 0.0f;
    alpha[0][1] = 0.0f;
    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        int forced = known_bit(k);

        for (prev = 0; prev < 2; prev++) {
            for (curr = 0; curr < 2; curr++) {
                float re, im;

                if (forced >= 0 && curr != forced) {
                    gamma[k][prev][curr] = neg;
                } else {
                    bit_corr(d, k, scale, phi_ref[k], tc[prev * 2 + curr],
                             ts[prev * 2 + curr], &re, &im);
                    gamma[k][prev][curr] = re;
                }
            }
        }
        for (curr = 0; curr < 2; curr++) {
            float best = neg;

            for (prev = 0; prev < 2; prev++) {
                float c = alpha[k][prev] + gamma[k][prev][curr];
                if (c > best)
                    best = c;
            }
            alpha[k + 1][curr] = best;
        }
    }
    beta[ECZAS_FRAME_BITS][0] = 0.0f;
    beta[ECZAS_FRAME_BITS][1] = 0.0f;
    for (k = ECZAS_FRAME_BITS - 1; k >= 0; k--) {
        for (prev = 0; prev < 2; prev++) {
            float best = neg;

            for (curr = 0; curr < 2; curr++) {
                float c = gamma[k][prev][curr] + beta[k + 1][curr];
                if (c > best)
                    best = c;
            }
            beta[k][prev] = best;
        }
    }
    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        float m1 = neg;
        float m0 = neg;

        for (prev = 0; prev < 2; prev++) {
            float c1 = alpha[k][prev] + gamma[k][prev][1] + beta[k + 1][1];
            float c0 = alpha[k][prev] + gamma[k][prev][0] + beta[k + 1][0];

            if (c1 > m1)
                m1 = c1;
            if (c0 > m0)
                m0 = c0;
        }
        llr[k] = m1 - m0;
        {
            int kb = known_bit(k);
            if (kb >= 0)
                bits[k] = (uint8_t)kb;
            else
                bits[k] = (uint8_t)(m1 >= m0);
        }
    }
}

/* |LLR| in the units the Z06 chase already uses. full is the noiseless
 * single-bit gap at this frame's amplitude, mapped onto |D| so a clean
 * bit sits near the old radian margin and 0.70*|D| is still 70% of an eye. */
static void llr_to_margin(const eczas_demod_t *d, double scale,
                          const float tc[4][ECZAS_BIT_MS], const float ts[4][ECZAS_BIT_MS],
                          const float llr[ECZAS_FRAME_BITS], float margin[ECZAS_FRAME_BITS])
{
    float gap_sum = 0.0f;
    float amp_sum = 0.0f;
    float full, depth;
    int prev, curr, s, k, namp;

    for (prev = 0; prev < 2; prev++) {
        for (curr = 0; curr < 2; curr++) {
            int a = prev * 2 + curr;
            int b = prev * 2 + (1 - curr);
            float dot = 0.0f;
            float ea = 0.0f;

            for (s = 0; s < ECZAS_BIT_MS; s++) {
                ea += tc[a][s] * tc[a][s] + ts[a][s] * ts[a][s];
                dot += tc[a][s] * tc[b][s] + ts[a][s] * ts[b][s];
            }
            gap_sum += ea - dot;
        }
    }
    namp = ECZAS_FRAME_BITS * ECZAS_BIT_MS;
    for (s = 0; s < namp; s++)
        amp_sum += amp_wide_at(d, d->frame_m0 + (double)s * scale);
    /* An isolated flip moves two branches, so a clean |LLR| is about twice
     * one branch gap. Mapping that onto |D| puts a clean bit on the old
     * radian margin and leaves 0.70*|D| as 70% of an eye. */
    full = 2.0f * (gap_sum / 4.0f) * (amp_sum / (float)namp);
    if (!(full > 1.0e-8f))
        full = 1.0e-8f;
    depth = fabsf(d->frame_D);
    if (depth < 0.20f)
        depth = 0.20f;
    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        if (known_bit(k) >= 0)
            margin[k] = 10.0f;
        else
            margin[k] = fabsf(llr[k]) / full * depth;
    }
}

/* Replace per-bit phase with a weighted line a + b*k. The slope is the
 * residual frequency; averaging the whole frame is what pulls the
 * reference inside the noise of a single bit. Preamble bits are known,
 * so they always vote. Payload bits vote only when their branch gap is
 * positive. */
static void refine_phi_line(const eczas_demod_t *d, double scale,
                            const float tc[4][ECZAS_BIT_MS],
                            const float ts[4][ECZAS_BIT_MS],
                            const uint8_t bits[ECZAS_FRAME_BITS],
                            float phi[ECZAS_FRAME_BITS], int use_payload)
{
    float meas[ECZAS_FRAME_BITS];
    float wgt[ECZAS_FRAME_BITS];
    int k;
    int prev = 1;
    const int W = 24;

    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        int kb = known_bit(k);
        int bit = (kb >= 0) ? kb : (int)bits[k];
        int idx = prev * 2 + bit;
        float re, im, other, i2, ang, gap;

        if (k == 0) {
            float re0, re1;
            bit_corr(d, 0, scale, phi[0], tc[bit], ts[bit], &re0, &im);
            bit_corr(d, 0, scale, phi[0], tc[2 + bit], ts[2 + bit], &re1, &im);
            prev = (re1 >= re0) ? 1 : 0;
            idx = prev * 2 + bit;
        }
        bit_corr(d, k, scale, phi[k], tc[idx], ts[idx], &re, &im);
        bit_corr(d, k, scale, phi[k], tc[prev * 2 + (1 - bit)],
                 ts[prev * 2 + (1 - bit)], &other, &i2);
        ang = (re * re + im * im > 1.0e-20f) ? atan2f(im, re) : 0.0f;
        gap = re - other;
        meas[k] = phi[k] + ang;
        if (k >= 1)
            meas[k] = meas[k - 1] + wrapf(meas[k] - meas[k - 1]);
        /* Known bits (preamble and the 101 entry) anchor the average.
         * Doubling their weight is what keeps the marker bits from
         * walking the phase between those two fixed runs. */
        if (known_bit(k) >= 0)
            wgt[k] = ((gap > 0.02f) ? gap : 0.02f) * 2.0f;
        else if (use_payload && gap > 0.0f)
            wgt[k] = gap;
        else
            wgt[k] = 0.0f;
        prev = bit;
    }
    /* Centered average, not a single line: the frozen NCO still slews a
     * few tenths of a hertz over the frame, and a line leaves that
     * curvature in the metric. A ramp has no lag through a centered
     * window. */
    for (k = 0; k < ECZAS_FRAME_BITS; k++) {
        int j;
        double wsum = 0.0;
        double acc = 0.0;
        for (j = k - W; j <= k + W; j++) {
            double w;
            if (j < 0 || j >= ECZAS_FRAME_BITS)
                continue;
            w = (double)wgt[j];
            if (!(w > 0.0))
                continue;
            wsum += w;
            acc += w * (double)meas[j];
        }
        if (wsum > 0.0)
            phi[k] = wrapf((float)(acc / wsum));
    }
}

static void decide_coherent(eczas_demod_t *d, uint8_t bits[ECZAS_FRAME_BITS],
                            float margin[ECZAS_FRAME_BITS])
{
    float tc[4][ECZAS_BIT_MS];
    float ts[4][ECZAS_BIT_MS];
    float phi_ref[ECZAS_FRAME_BITS];
    float llr[ECZAS_FRAME_BITS];
    double scale = frame_scale(d);
    int iter;

    build_branches(d, tc, ts);
    /* Bits from the per-survivor loop, then a phase track along those
     * bits. One bit's angle is too noisy to steer the metric; two passes
     * of a centered average throw that jitter away and keep the residual
     * frequency. */
    viterbi_psp(d, scale, tc, ts, bits);
    d->frame_dd_integ = track_phi(d, scale, tc, ts, bits, phi_ref, 0);
    for (iter = 0; iter < 2; iter++) {
        refine_phi_line(d, scale, tc, ts, bits, phi_ref, 1);
        map_bits(d, scale, tc, ts, phi_ref, bits, llr);
    }
    llr_to_margin(d, scale, tc, ts, llr, margin);
}

static int marker_at(const eczas_demod_t *d, double m0)
{
    int k;
    uint8_t marker = 0;
    float D = 0.0f;
    float pref = 0.0f;

    estimate_depth(d, m0, &D, &pref);
    for (k = 16; k < 24; k++) {
        float ph = phase_at(d, m0 + 20.0 * (double)k + bit_phase_ms(d));
        float rel = wrapf(ph - pref);
        int bit = (fabsf(rel) <= fabsf(wrapf(rel - D))) ? 1 : 0;

        if (bit)
            marker = (uint8_t)(marker | (uint8_t)(1u << (7 - (k - 16))));
    }
    return marker;
}

static void decide_diff(const eczas_demod_t *d, uint8_t bits[ECZAS_FRAME_BITS])
{
    int state = 1;
    int k;
    float half = fabsf(d->frame_D) * 0.5f;

    for (k = 0; k < ECZAS_PREAMBLE_BITS; k++)
        bits[k] = (uint8_t)preamble_bit(k);
    /* 0x5555 ends on a "1". Differential decoding of the payload starts
     * from that known state so a noisy sync bit cannot invert the rest.
     */
    for (k = ECZAS_PREAMBLE_BITS; k < ECZAS_FRAME_BITS; k++) {
        float p = phase_at(d, d->frame_m0 + 20.0 * (double)k + bit_phase_ms(d));
        float pp = phase_at(d, d->frame_m0 + 20.0 * (double)(k - 1) + bit_phase_ms(d));
        if (fabsf(wrapf(p - pp)) > half)
            state ^= 1;
        bits[k] = (uint8_t)state;
    }
}

static float current_cnr(const eczas_demod_t *d)
{
    float mi, mq, power, carrier, noise, n100, cnr;
    float enbw;

    if (d->cnr_n < 40)
        return d->last_cnr_db;
    mi = d->cnr_i / (float)d->cnr_n;
    mq = d->cnr_q / (float)d->cnr_n;
    power = d->cnr_p / (float)d->cnr_n;
    carrier = mi * mi + mq * mq;
    noise = power - carrier;
    if (noise < 1.0e-12f)
        noise = 1.0e-12f;
    enbw = d->fir_enbw_hz;
    if (enbw < 10.0f)
        enbw = 10.0f;
    /* |mean| is A/2, so carrier power A^2/2 is 2*|mean|^2.
     * The measured noise sits in the FIR's equivalent bandwidth.
     * A factor of 0.5 lines the estimate up with the synth's CNR
     * (carrier / one-sided noise in 100 Hz) on a locked idle carrier.
     */
    n100 = noise * (100.0f / enbw);
    cnr = (2.0f * carrier) / n100;
    if (!(cnr > 1.0e-6f))
        return 0.0f;
    return 10.0f * log10f(cnr);
}

static int64_t q16_at(double n);
static void note_dec(eczas_demod_t *d, double m);

static int bit_of(const uint8_t b[12], int k)
{
    return (b[k >> 3] >> (7 - (k & 7))) & 1;
}

/* Ideal unipolar phase. depth is signed: bit 0 sits at `depth`, idle and
 * bit 1 sit at 0. t_ms is milliseconds after t0, the start of the ramp.
 * ramp_ms is the edge chosen for this frame (1, 10 or 19). */
static float ideal_phase_ms(const uint8_t b[12], double t_ms, float depth, int ramp_ms)
{
    int k;
    double u;
    int bit, prev;
    float p0, p1;

    if (t_ms < 0.0)
        return 0.0f;
    if (ramp_ms < 1)
        ramp_ms = 19;
    k = (int)(t_ms / (double)ECZAS_BIT_MS);
    u = t_ms - (double)k * (double)ECZAS_BIT_MS;
    if (k >= ECZAS_FRAME_BITS)
        k = ECZAS_FRAME_BITS - 1;
    bit = bit_of(b, k);
    prev = (k == 0) ? 1 : bit_of(b, k - 1);
    p0 = prev ? 0.0f : depth;
    p1 = bit ? 0.0f : depth;
    if (u < (double)ramp_ms && p0 != p1)
        return p0 + (p1 - p0) * (float)(u / (double)ramp_ms);
    return p1;
}

/* Phase the wide timing filter would emit, including the CIC the live
 * signal passed through. ref[s] is that phase at the baseband instant
 * m_to_n maps back to t0 + s milliseconds. */
static void filtered_frame(const eczas_demod_t *d, const uint8_t b[12], float depth,
                           float *ref, int nref, int ramp_ms)
{
    /* One complex sample per millisecond. A 19 ms ramp moves 0.03 rad in
     * that millisecond, so the CIC's average and the sample at its centre
     * agree well enough that the input-rate integrator is not worth it.
     * A 1 ms ramp is steeper; the wide FIR, not this 1 ms grid, sets how
     * sharp the reference edge is. */
    enum { LEAD_MS = 200, TAIL_MS = 80, SIM_MAX = 2400 };
    float zi[ECZAS_LPF_TAPS], zq[ECZAS_LPF_TAPS];
    float sim[SIM_MAX];
    int fir_pos = 0;
    int R = d->R;
    int n0 = LEAD_MS * R;
    double m_t0 = ((double)n0 + 1.0 + (double)d->gd_cic) / (double)R
        + (double)d->gd_fir - 1.0;
    int m, s, nsim;

    memset(zi, 0, sizeof zi);
    memset(zq, 0, sizeof zq);
    memset(sim, 0, sizeof sim);
    nsim = LEAD_MS + nref + TAIL_MS + (int)d->gd_fir + 4;
    if (nsim > SIM_MAX)
        nsim = SIM_MAX;
    for (m = 0; m < nsim; m++) {
        double n_center = (double)((m + 1) * R - 1) - (double)d->gd_cic;
        double t_ms = (n_center - (double)n0) / (double)R;
        float ph = ideal_phase_ms(b, t_ms, depth, ramp_ms);
        float si = 0.0f, sq = 0.0f;
        int p, t;
        zi[fir_pos] = cosf(ph);
        zq[fir_pos] = sinf(ph);
        p = fir_pos;
        for (t = 0; t < ECZAS_LPF_TAPS; t++) {
            si += d->fir_hw[t] * zi[p];
            sq += d->fir_hw[t] * zq[p];
            if (--p < 0)
                p = ECZAS_LPF_TAPS - 1;
        }
        fir_pos++;
        if (fir_pos >= ECZAS_LPF_TAPS)
            fir_pos = 0;
        sim[m] = atan2f(sq, si);
    }
    for (s = 0; s < nref; s++) {
        double mm = m_t0 + (double)s;
        int i0 = (int)mm;
        float frac = (float)(mm - (double)i0);
        float a, bv, dp;
        if (i0 < 1)
            i0 = 1;
        if (i0 >= nsim - 1)
            i0 = nsim - 2;
        a = sim[i0];
        bv = sim[i0 + 1];
        dp = wrapf(bv - a);
        ref[s] = a + frac * dp;
    }
}

/* obs(t) ≈ ref(t - tau) ≈ ref(t) - tau * d(ref)/dt, so the phase error
 * regresses on the template slope with coefficient -tau. A carrier-phase
 * offset is the intercept and drops out. Mean-removing the error instead
 * would cancel tau on a linear ramp, which is why a cost search sat on a
 * flat valley a few tenths of a millisecond wide. */
static double refine_t0(const eczas_demod_t *d, double m0, const uint8_t b[12])
{
    float depth = (d->frame_D < 0.0f) ? -0.62832f : 0.62832f;
    float ref[ECZAS_FRAME_BITS * ECZAS_BIT_MS];
    double tau = 0.0;
    /* Baseband samples per transmitter millisecond. The decision line's
     * period is the sample-clock error: a 200 ppm fast clock stretches a
     * 1.92 s frame by 0.4 ms, and an unstretched model reads that as a
     * t0 bias of about half of it. */
    double scale = 1.0;
    int nref = ECZAS_FRAME_BITS * ECZAS_BIT_MS;
    int n = 0;
    int s;

    if (d->dec_n >= 2 && d->dec_period > 1.0)
        scale = d->dec_period / 3000.0;

    {
        int ramp = d->frame_ramp_ms;
        if (ramp != 1 && ramp != 10 && ramp != 19)
            ramp = 19;
        filtered_frame(d, b, depth, ref, nref, ramp);
    }
    /* e = a + b*t + c*slope, with obs(t) ≈ ref(t) - tau*slope, so tau = -c.
     * The time term absorbs a residual frequency ramp, which otherwise
     * leaks into tau because the bit pattern is not symmetric. */
    {
        double tmid = 0.5 * (double)nref;
        double A[3][3];
        double y[3];
        int i, k, row;
        memset(A, 0, sizeof A);
        memset(y, 0, sizeof y);
        for (s = 1; s < nref; s++) {
            double slope = (double)ref[s] - (double)ref[s - 1];
            double t, e;
            /* The linear ramp is about 0.033 rad/ms. Steeper samples are
             * FIR ringing, and slope^2 would let them dominate the fit. */
            if (fabs(slope) < 0.010 || fabs(slope) > 0.050)
                continue;
            t = ((double)s - tmid) * 0.001;
            e = (double)wrapf(phase_wide_at(d, m0 + (double)s * scale) - ref[s]);
            A[0][0] += 1.0;
            A[0][1] += t;
            A[0][2] += slope;
            A[1][1] += t * t;
            A[1][2] += t * slope;
            A[2][2] += slope * slope;
            y[0] += e;
            y[1] += t * e;
            y[2] += slope * e;
            n++;
        }
        A[1][0] = A[0][1];
        A[2][0] = A[0][2];
        A[2][1] = A[1][2];
        if (n < 30)
            return m0;
        for (row = 0; row < 3; row++) {
            int piv = row;
            double f;
            for (i = row + 1; i < 3; i++)
                if (fabs(A[i][row]) > fabs(A[piv][row]))
                    piv = i;
            if (fabs(A[piv][row]) < 1.0e-12)
                return m0;
            if (piv != row) {
                for (k = 0; k < 3; k++) {
                    double tmp = A[row][k];
                    A[row][k] = A[piv][k];
                    A[piv][k] = tmp;
                }
                {
                    double tmp = y[row];
                    y[row] = y[piv];
                    y[piv] = tmp;
                }
            }
            f = A[row][row];
            for (k = row; k < 3; k++)
                A[row][k] /= f;
            y[row] /= f;
            for (i = 0; i < 3; i++) {
                double g;
                if (i == row)
                    continue;
                g = A[i][row];
                for (k = row; k < 3; k++)
                    A[i][k] -= g * A[row][k];
                y[i] -= g * y[row];
            }
        }
        tau = -y[2];
    }
    if (tau > 1.5)
        tau = 1.5;
    if (tau < -1.5)
        tau = -1.5;
    return m0 + tau * scale;
}

/* y = epoch + slot * period. Period stays inside ±300 ppm of nominal.
 * With one point the period is nominal. Two or more points are ordinary
 * least squares; a clamped slope gets a fresh intercept. */
static void line_fit(const eczas_demod_pt_t *pt, int n, double nominal,
                     double *epoch, double *period)
{
    const double ppm = 300.0e-6;
    double lo = nominal * (1.0 - ppm);
    double hi = nominal * (1.0 + ppm);
    double b, a;
    int i;

    if (n <= 1) {
        *period = nominal;
        *epoch = (n == 1) ? pt[0].y - nominal * (double)pt[0].slot : 0.0;
        return;
    }
    {
        double sm = 0.0, ym = 0.0, sxx = 0.0, sxy = 0.0;

        for (i = 0; i < n; i++) {
            sm += (double)pt[i].slot;
            ym += pt[i].y;
        }
        sm /= (double)n;
        ym /= (double)n;
        for (i = 0; i < n; i++) {
            double ds = (double)pt[i].slot - sm;
            sxx += ds * ds;
            sxy += ds * (pt[i].y - ym);
        }
        /* Two points one slot apart have sxx = 0.5 and a well-defined
         * slope. Only a zero span is degenerate. */
        if (!(sxx > 1.0e-6))
            b = nominal;
        else
            b = sxy / sxx;
    }
    if (!(b > lo))
        b = lo;
    if (b > hi)
        b = hi;
    a = 0.0;
    for (i = 0; i < n; i++)
        a += pt[i].y - b * (double)pt[i].slot;
    *epoch = a / (double)n;
    *period = b;
}

/* Keep the newest point plus older ones that are still inside the cap
 * and the time span. Oldest is index 0. */
static void line_keep(eczas_demod_pt_t *pt, int *n, int slot, double y, double span)
{
    if (*n >= ECZAS_DEMOD_LINE) {
        memmove(&pt[0], &pt[1], (ECZAS_DEMOD_LINE - 1) * sizeof pt[0]);
        *n = ECZAS_DEMOD_LINE - 1;
    }
    pt[*n].slot = slot;
    pt[*n].y = y;
    (*n)++;
    while (*n >= 2 && (pt[*n - 1].y - pt[0].y) > span) {
        memmove(&pt[0], &pt[1], (size_t)(*n - 1) * sizeof pt[0]);
        (*n)--;
    }
}

/* Emit this frame now. The line includes it and nothing after it, so
 * the reported t0 does not depend on samples that have not arrived and
 * not on how those samples are grouped into process() calls. */
static void grid_emit(eczas_demod_t *d, eczas_demod_frame_t *fr, double raw_n)
{
    double nominal = 3.0 * (double)d->cfg.fs_in;
    double span = 900.0 * (double)d->cfg.fs_in;
    double reported;
    int slot = 0;

    /* A 24-bit start is a noisier t0 than the 16-bit parabola. The first
     * two reports are raw, and opposite-signed noise on them walks the
     * second-hand slope past 1 ms. A residual under 1.5 ms is noise, not
     * a different bit: report the previous line instead. */
    if (d->frame_soft && d->grid_n >= 1) {
        double period = (d->grid_period > 1.0) ? d->grid_period : nominal;
        int pslot = (int)llround((raw_n - d->grid_epoch) / period);
        double pred = d->grid_epoch + (double)pslot * period;
        double lim = 1.5 * (double)d->cfg.fs_in / 1000.0;
        if (fabs(raw_n - pred) <= lim)
            raw_n = pred;
    }
    if (d->grid_n > 0) {
        double period = (d->grid_period > 1.0) ? d->grid_period : nominal;
        double pred;

        slot = (int)llround((raw_n - d->grid_epoch) / period);
        pred = d->grid_epoch + (double)slot * period;
        /* Not an integer slot of the fitted line (60 ms, the old 2% of
         * a nominal 3 s). Start a new line rather than bend this one. */
        if (slot <= d->grid_pt[d->grid_n - 1].slot
            || fabs(raw_n - pred) > 0.02 * nominal) {
            d->grid_n = 0;
            slot = 0;
        }
    }
    line_keep(d->grid_pt, &d->grid_n, slot, raw_n, span);
    line_fit(d->grid_pt, d->grid_n, nominal, &d->grid_epoch, &d->grid_period);
    if (d->grid_n >= 3)
        reported = d->grid_epoch + (double)slot * d->grid_period;
    else
        reported = raw_n;
    fr->t0_q16 = q16_at(reported);
    if (d->on_frame)
        d->on_frame(d->user, fr);
}

/* A differential slip inverts every bit after a bad toggle. Only the four
 * weakest toggle decisions (smallest ||Δφ| - |D|/2|, and only when that
 * margin is below the frame threshold) are tried, alone and in pairs.
 * One raw toggle error otherwise destroys the rest of the frame; trying
 * every index manufactures codewords out of noise. */
static int diff_repair(const eczas_demod_t *d, uint8_t bits[ECZAS_FRAME_BITS],
                       uint8_t bytes[12], float depth, int *n_slip)
{
    uint8_t orig[ECZAS_FRAME_BITS];
    float sm[ECZAS_FRAME_BITS];
    int idx[SLIP_WEAK_MAX];
    float mv[SLIP_WEAK_MAX];
    int nweak = 0;
    int i, j, k;
    float thresh;

    *n_slip = 0;
    memcpy(orig, bits, sizeof orig);
    bits_to_bytes(bits, bytes);
    if (time_within_budget(bytes, 0))
        return REPAIR_TIME;
    if (is_foreign(bytes))
        return REPAIR_FOREIGN;

    for (k = 0; k < ECZAS_PREAMBLE_BITS; k++)
        sm[k] = 10.0f;
    for (k = ECZAS_PREAMBLE_BITS; k < ECZAS_FRAME_BITS; k++) {
        float p = phase_at(d, d->frame_m0 + 20.0 * (double)k + bit_phase_ms(d));
        float pp = phase_at(d, d->frame_m0 + 20.0 * (double)(k - 1) + bit_phase_ms(d));
        float ad = fabsf(wrapf(p - pp));

        sm[k] = fabsf(ad - fabsf(d->frame_D) * 0.5f);
    }
    thresh = candidate_thresh(sm, ECZAS_PREAMBLE_BITS, ECZAS_FRAME_BITS, 0.22f * depth, 0.50f);
    for (k = ECZAS_PREAMBLE_BITS; k < ECZAS_FRAME_BITS; k++)
        keep_smallest(idx, mv, &nweak, SLIP_WEAK_MAX, thresh, k, sm[k]);
    sort_by_margin(idx, mv, nweak);

    for (i = 0; i < nweak; i++) {
        memcpy(bits, orig, sizeof orig);
        for (k = idx[i]; k < ECZAS_FRAME_BITS; k++)
            bits[k] = (uint8_t)(1u - bits[k]);
        bits_to_bytes(bits, bytes);
        if (time_within_budget(bytes, 1)) {
            *n_slip = 1;
            return REPAIR_TIME;
        }
    }
    for (i = 0; i < nweak; i++) {
        for (j = i + 1; j < nweak; j++) {
            int lo = idx[i] < idx[j] ? idx[i] : idx[j];
            int hi = idx[i] < idx[j] ? idx[j] : idx[i];

            memcpy(bits, orig, sizeof orig);
            for (k = lo; k < hi; k++)
                bits[k] = (uint8_t)(1u - bits[k]);
            bits_to_bytes(bits, bytes);
            if (time_within_budget(bytes, 2)) {
                *n_slip = 2;
                return REPAIR_TIME;
            }
        }
    }
    memcpy(bits, orig, sizeof orig);
    bits_to_bytes(bits, bytes);
    return REPAIR_NONE;
}

static void finish_frame(eczas_demod_t *d, const uint8_t bytes[12], int detector,
                         int foreign, int n_flip, int n_slip)
{
    eczas_demod_frame_t fr;
    double m_ref;
    double raw_n;

    memset(&fr, 0, sizeof fr);
    memcpy(fr.bytes, bytes, 12);
    m_ref = refine_t0(d, d->frame_m0, bytes);
    raw_n = m_to_n(d, m_ref);
    /* Only a validated time frame votes. A corrected frame may have been
     * read a fraction of a bit early, and its vote would drag the clock
     * there. A decoy does not vote. */
    if (!foreign) {
        uint8_t outb[12];
        eczas_time_fields_t fields;
        int nerr = 0;
        eczas_frame_status_t st = eczas_frame_decode(bytes, outb, &fields, &nerr);

        if (st == ECZAS_FRAME_OK || st == ECZAS_FRAME_OK_RS || st == ECZAS_FRAME_OK_SK1)
            note_dec(d, d->dec_last_peak);
    }
    fr.D_deg = d->frame_D * (180.0f / (float)M_PI);
    fr.cnr_db = current_cnr(d);
    fr.detector = detector;
    fr.foreign = foreign;
    fr.n_flip = n_flip;
    fr.n_slip = n_slip;
    grid_emit(d, &fr, raw_n);
}

/* The preamble was recognized as 0x60 and the repair budget still failed.
 * Report the coherent detector's bits with no flips and no slips, and do
 * not let this frame move the timing line. */
static void emit_failed_time(eczas_demod_t *d, const uint8_t bytes[12])
{
    eczas_demod_frame_t fr;
    double raw_n;
    double nominal;
    double m_ref;

    memset(&fr, 0, sizeof fr);
    memcpy(fr.bytes, bytes, 12);
    m_ref = refine_t0(d, d->frame_m0, bytes);
    raw_n = m_to_n(d, m_ref);
    nominal = 3.0 * (double)d->cfg.fs_in;
    if (d->grid_n >= 3 && d->grid_period > 1.0) {
        int slot = (int)llround((raw_n - d->grid_epoch) / d->grid_period);
        double pred = d->grid_epoch + (double)slot * d->grid_period;

        if (fabs(raw_n - pred) <= 0.02 * nominal)
            raw_n = pred;
    }
    fr.t0_q16 = q16_at(raw_n);
    fr.D_deg = d->frame_D * (180.0f / (float)M_PI);
    fr.cnr_db = current_cnr(d);
    fr.detector = ECZAS_DET_COHERENT;
    fr.foreign = 0;
    fr.n_flip = 0;
    fr.n_slip = 0;
    if (d->on_frame)
        d->on_frame(d->user, &fr);
}

static void emit_frame(eczas_demod_t *d)
{
    uint8_t coh_bits[ECZAS_FRAME_BITS];
    uint8_t coh_raw[ECZAS_FRAME_BITS];
    uint8_t diff_bits[ECZAS_FRAME_BITS];
    float margin[ECZAS_FRAME_BITS];
    uint8_t bytes[12];
    int mode = d->cfg.mode;
    int kind = REPAIR_NONE;
    int n_flip = 0;
    int n_slip = 0;
    int detector = ECZAS_DET_COHERENT;
    float depth = fabsf(d->frame_D);

    memset(margin, 0, sizeof margin);
    memset(bytes, 0, sizeof bytes);
    memset(coh_raw, 0, sizeof coh_raw);

    /* A marker recognized as 0x1F is a decoy. Do not search it into a time. */
    if (d->frame_dcd == -1) {
        if (mode == ECZAS_DEMOD_DIFFERENTIAL) {
            decide_diff(d, diff_bits);
            bits_to_bytes(diff_bits, bytes);
            detector = ECZAS_DET_DIFFERENTIAL;
        } else {
            decide_coherent(d, coh_bits, margin);
            bits_to_bytes(coh_bits, bytes);
        }
        if (is_foreign(bytes) || bytes[2] == 0x1F)
            finish_frame(d, bytes, detector, 1, 0, 0);
        return;
    }

    if (mode != ECZAS_DEMOD_DIFFERENTIAL) {
        decide_coherent(d, coh_bits, margin);
        memcpy(coh_raw, coh_bits, sizeof coh_raw);
        kind = chase(coh_bits, margin, bytes, depth, &n_flip);
        detector = ECZAS_DET_COHERENT;
    }
    if (kind != REPAIR_TIME && kind != REPAIR_FOREIGN
        && mode != ECZAS_DEMOD_COHERENT) {
        decide_diff(d, diff_bits);
        n_flip = 0;
        kind = diff_repair(d, diff_bits, bytes, depth, &n_slip);
        detector = ECZAS_DET_DIFFERENTIAL;
        if (kind != REPAIR_TIME)
            n_slip = 0;
    }
    if (kind == REPAIR_TIME) {
        finish_frame(d, bytes, detector, 0, n_flip, n_slip);
        return;
    }
    if (kind == REPAIR_FOREIGN) {
        finish_frame(d, bytes, detector, 1, 0, 0);
        return;
    }
    /* Still failing. Only a recognized 0x60 is reported, and never as a
     * time built from a 0x1F pattern. */
    if (d->frame_dcd != 1)
        return;
    if (mode == ECZAS_DEMOD_DIFFERENTIAL) {
        decide_coherent(d, coh_bits, margin);
        memcpy(coh_raw, coh_bits, sizeof coh_raw);
    }
    bits_to_bytes(coh_raw, bytes);
    /* Differential mode reaches here without having tried the coherent
     * bytes. When those bytes are already a time inside the budget, they
     * are the frame: dropping them is how a 0x60 under AM and the image
     * disappeared even though the trajectory detector had it. */
    if (time_within_budget(bytes, 0)) {
        finish_frame(d, bytes, ECZAS_DET_COHERENT, 0, 0, 0);
        return;
    }
    if (is_foreign(bytes))
        return;
    emit_failed_time(d, bytes);
}

static int64_t q16_at(double n)
{
    return (int64_t)llround(n * 65536.0);
}

static void on_dcd(eczas_demod_t *d, int on, double n_sig)
{
    if (d->on_dcd)
        d->on_dcd(d->user, on, q16_at(n_sig));
}

static void arm_frame(eczas_demod_t *d, double m0)
{
    float D = 0.0f;
    float pref = 0.0f;
    double n0;

    estimate_depth(d, m0, &D, &pref);
    n0 = m_to_n(d, m0);
    d->frame_on = 1;
    d->frame_adj = 0;
    d->frame_ramp_ms = 19;
    d->frame_soft = 0;
    d->frame_m0 = m0;
    d->frame_n0 = n0;
    d->frame_q16 = q16_at(n0);
    d->frame_D = D;
    d->frame_phi_ref = pref;
    d->frame_dd_integ = 0.0f;
    d->frame_f_freeze = d->freq_hold ? d->f_hold : d->f_base;
    d->frame_m_freeze = (double)d->bb_count;
    d->frame_drift = (d->drift_n >= 8 && fabsf(d->drift_hz_s) >= 0.03f)
        ? d->drift_hz_s : 0.0f;
    d->frame_dcd = 0;
    d->n_cand = 0;
}

static float score24_tmpl(const eczas_demod_t *d, double m0, const float *tmpl, float energy);

/* Sub-sample peak of one 24-bit template. The 16-bit parabola sits on
 * the alternating image; this one follows the marker. */
static double refine_score24(const eczas_demod_t *d, double base, int which, int lead)
{
    int i;
    double m_best = base;
    float rb = -1.0f;
    const float *tmpl;
    float energy;
    float sy = 0.0f, stt = 0.0f, sttt = 0.0f, stttt = 0.0f;
    float sty = 0.0f, stty = 0.0f;
    float a11, a12, a22, b1, b2, det, b, c;

    if (which < 0 || which > 1)
        return base;
    tmpl = lead ? d->tmpl24_pre[which] : d->tmpl24[which];
    energy = lead ? d->tmpl24_pre_e[which] : d->tmpl24_e[which];
    for (i = -8; i <= 8; i++) {
        double mc = base + (double)i * 0.25;
        float s = score24_tmpl(d, mc, tmpl, energy);
        if (s > rb) {
            rb = s;
            m_best = mc;
        }
    }
    for (i = -4; i <= 4; i++) {
        float t = (float)i * 0.25f;
        float s = score24_tmpl(d, m_best + (double)t, tmpl, energy);
        float t2 = t * t;
        sy += s;
        stt += t2;
        sttt += t2 * t;
        stttt += t2 * t2;
        sty += t * s;
        stty += t2 * s;
    }
    a11 = stt;
    a12 = sttt;
    a22 = stttt;
    b1 = sty;
    b2 = stty;
    det = a11 * a22 - a12 * a12;
    if (!(det > 1.0e-8f))
        return m_best;
    b = (b1 * a22 - a12 * b2) / det;
    c = (a11 * b2 - a12 * b1) / det;
    (void)sy;
    if (!(c < -1.0e-4f))
        return m_best;
    b = -b / (2.0f * c);
    if (b > 0.5f)
        b = 0.5f;
    if (b < -0.5f)
        b = -0.5f;
    return m_best + (double)b;
}

static double refine_peak(const eczas_demod_t *d, double base)
{
    int i;
    double m_best = base;
    float rb = fabsf(corr_at(d, base));
    float sy = 0.0f, stt = 0.0f, sttt = 0.0f, stttt = 0.0f;
    float sty = 0.0f, stty = 0.0f;
    float a11, a12, a22, b1, b2, det, b, c;

    for (i = -24; i <= 24; i++) {
        double mc = base + (double)i * 0.25;
        float r = fabsf(corr_at(d, mc));
        if (r > rb) {
            rb = r;
            m_best = mc;
        }
    }
    if (rb < 0.55f)
        return -1.0;
    /* Least-squares parabola over ±1.5 ms. Three-point interpolation
     * was following the noise on a broad peak. */
    for (i = -6; i <= 6; i++) {
        float t = (float)i * 0.25f;
        float r = fabsf(corr_at(d, m_best + (double)t));
        float t2 = t * t;
        sy += r;
        stt += t2;
        sttt += t2 * t;
        stttt += t2 * t2;
        sty += t * r;
        stty += t2 * r;
    }
    /* Solve the centered system for y = A + B t + C t^2.
     * t is symmetric, so the odd sums vanish and B, C decouple. */
    a11 = stt;
    a12 = sttt;
    a22 = stttt;
    b1 = sty;
    b2 = stty - sy * stt / 13.0f;
    a22 -= stt * stt / 13.0f;
    det = a11 * a22 - a12 * a12;
    if (!(fabsf(det) > 1.0e-6f))
        return m_best;
    b = (b1 * a22 - a12 * b2) / det;
    c = (a11 * b2 - a12 * b1) / det;
    if (!(c < -1.0e-4f))
        return m_best;
    {
        float delta = -b / (2.0f * c);
        if (delta > 0.75f)
            delta = 0.75f;
        if (delta < -0.75f)
            delta = -0.75f;
        return m_best + (double)delta;
    }
}

static void note_dec(eczas_demod_t *d, double m)
{
    const double nominal = 3000.0;
    double span = 900.0 * 1000.0;
    double period;
    double pred;
    int slot;

    /* The unsnapped correlation peak votes. A peak we pulled onto the
     * line by more than a few milliseconds must not vote: its position
     * is the prediction, and voting would lock a bad epoch in. */
    if (d->dec_n <= 0) {
        d->dec_pt[0].slot = 0;
        d->dec_pt[0].y = m;
        d->dec_n = 1;
        d->dec_epoch = m;
        d->dec_period = nominal;
        return;
    }
    period = (d->dec_period > 1.0) ? d->dec_period : nominal;
    slot = (int)llround((m - d->dec_epoch) / period);
    pred = d->dec_epoch + (double)slot * period;
    if (fabs(m - pred) > 0.008 * period)
        return;
    if (d->dec_n >= 2 && fabs(m - pred) > 5.0)
        return;
    if (slot <= d->dec_pt[d->dec_n - 1].slot)
        return;
    line_keep(d->dec_pt, &d->dec_n, slot, m, span);
    line_fit(d->dec_pt, d->dec_n, nominal, &d->dec_epoch, &d->dec_period);
}

static double dec_predict(const eczas_demod_t *d, double m)
{
    double period;
    double pred;
    int slot;

    if (d->dec_n < 2)
        return m;
    /* A strong correlation peak is already the preamble. Snapping it onto
     * the line moves clean recordings off their own bit clock. Only a weak
     * peak, the flat noisy one, is replaced. */
    if (d->dec_peak_rho >= 0.90f)
        return m;
    period = (d->dec_period > 1.0) ? d->dec_period : 3000.0;
    slot = (int)llround((m - d->dec_epoch) / period);
    pred = d->dec_epoch + (double)slot * period;
    if (fabs(pred - m) > 90.0)
        return m;
    return pred;
}

static void load_window_wide(const eczas_demod_t *d, double m0, float *w, int n)
{
    int i;
    float prev = phase_wide_at(d, m0);

    w[0] = prev;
    for (i = 1; i < n; i++) {
        float raw = phase_wide_at(d, m0 + (double)i);
        w[i] = w[i - 1] + wrapf(raw - prev);
        prev = raw;
    }
}

/* Mean-removed |correlation| of one slice. The first preamble bit is left
 * out of the ramp score: 0x680C ends on bit 0, so that edge is missing
 * and a shorter template would otherwise win. */
static float corr_abs_slice(const float *w, const float *tmpl, int i0, int n)
{
    float mean_w = 0.0f;
    float mean_t = 0.0f;
    float num = 0.0f;
    float ew = 0.0f;
    float et = 0.0f;
    float den;
    int i;

    if (n < 8)
        return 0.0f;
    for (i = 0; i < n; i++) {
        mean_w += w[i0 + i];
        mean_t += tmpl[i0 + i];
    }
    mean_w /= (float)n;
    mean_t /= (float)n;
    for (i = 0; i < n; i++) {
        float a = w[i0 + i] - mean_w;
        float b = tmpl[i0 + i] - mean_t;
        num += a * b;
        ew += a * a;
        et += b * b;
    }
    den = ew * et;
    if (!(den > 1.0e-12f))
        return 0.0f;
    return fabsf(num / sqrtf(den));
}

static float score24_tmpl(const eczas_demod_t *d, double m0, const float *tmpl, float energy)
{
    float w[ECZAS_DEMOD_TMPL24];

    if (m0 < 1.0)
        return 0.0f;
    if (m0 + (double)(ECZAS_DEMOD_TMPL24 - 1) > (double)(d->bb_count - 1))
        return 0.0f;
    load_window(d, m0, w, ECZAS_DEMOD_TMPL24);
    return fabsf(norm_corr(w, tmpl, energy, ECZAS_DEMOD_TMPL24));
}

static float score24_at(const eczas_demod_t *d, double m0, int which)
{
    if (which < 0 || which > 1)
        return 0.0f;
    return score24_tmpl(d, m0, d->tmpl24[which], d->tmpl24_e[which]);
}

static float ramp_bank_at(const eczas_demod_t *d, double m0, int idx)
{
    float w[ECZAS_DEMOD_TMPL];

    if (m0 < 1.0 || idx < 0 || idx > 2)
        return 0.0f;
    if (m0 + (double)(ECZAS_DEMOD_TMPL - 1) > (double)(d->bb_count - 1))
        return 0.0f;
    load_window_wide(d, m0, w, ECZAS_DEMOD_TMPL);
    return corr_abs_slice(w, d->tmpl_ramp[idx], ECZAS_BIT_MS,
                          ECZAS_DEMOD_TMPL - ECZAS_BIT_MS);
}

static void clear_burst(eczas_demod_t *d)
{
    d->n_cand = 0;
    d->span_rmax = 0.0f;
    d->span_line_rho = 0.0f;
    d->span_best_bb = 0;
}

static void resolve_candidates(eczas_demod_t *d)
{
    float rmax;
    float need;
    double lo, hi, latest, m_best, m_final;
    float s_best;
    int which_best;
    int step, nstep, k, i, pick;
    static const int ramps[3] = {1, 10, 19};
    /* A 10 ms edge still looks a lot like 19 ms after the 180 Hz filter.
     * Switching on a smaller gap moves t0 by half the difference and drops
     * frames at CNR 15, where the ramp really is 19 ms. */
    const float ramp_margin = 0.02f;
    float sc[3];
    double ml[3];
    int lead0 = 0;

    if (d->span_best_bb <= 0 || !(d->span_rmax > 0.0f))
        return;
    /* The armed bit has to be inside the scored window. Searching
     * earlier, while its marker is still off the end of the ring,
     * makes the one-bit-early image the only peak in view. */
    if ((double)(d->bb_count - 1) < d->frame_m0 + (double)(ECZAS_DEMOD_TMPL24 - 1))
        return;
    rmax = d->span_rmax;
    need = 0.64f;
    if (d->dec_n >= 4 && rmax >= 0.58f && d->span_line_rho >= rmax - 0.02f)
        need = 0.58f;
    if (rmax < need) {
        d->frame_adj = 1;
        clear_burst(d);
        return;
    }

    /* 0x5555|0x60 against 0x5555|0x1F, around the strongest 16-bit
     * peak. That peak is often the one-bit-late image (about 40 ms
     * after the ramp start when 0x680C precedes the frame). The marker
     * byte is what the two patterns do not share, so the larger 24-bit
     * score, not the earliest 16-bit peak, is the start. A wider look
     * back locks a noise sidelobe and arms a frame over the real one. */
    lo = d->span_best_m - 64.0;
    hi = d->span_best_m + 32.0;
    if (lo > d->frame_m0 - 4.0)
        lo = d->frame_m0 - 4.0;
    if (hi < d->frame_m0 + 4.0)
        hi = d->frame_m0 + 4.0;
    latest = (double)(d->bb_count - 1) - (double)(ECZAS_DEMOD_TMPL24 - 1);
    if (hi > latest)
        hi = latest;
    if (lo < 1.0)
        lo = 1.0;
    if (hi < lo) {
        /* Marker not in the ring yet. Keep the burst and try again. */
        return;
    }
    nstep = (int)(hi - lo);
    if (nstep < 0)
        nstep = 0;
    if (nstep > 480)
        nstep = 480;
    m_best = d->span_best_m;
    s_best = -1.0f;
    which_best = 0;
    for (step = 0; step <= nstep; step++) {
        double m = lo + (double)step;
        int wh;
        for (wh = 0; wh < 2; wh++) {
            float s = score24_at(d, m, wh);
            if (s > s_best) {
                s_best = s;
                m_best = m;
                which_best = wh;
            }
        }
    }
    for (k = -6; k <= 6; k++) {
        double m = m_best + (double)k * 0.25;
        float s = score24_at(d, m, which_best);
        if (s > s_best) {
            s_best = s;
            m_best = m;
        }
    }
    /* 0x680C ends on bit 0, so the idle-lead template has an edge that
     * the signal does not. The bit-0 lead is the matched one, and it
     * has to win by more than the noise on an ordinary idle gap. */
    {
        float s_pre = -1.0f;
        double m_pre = m_best;
        for (k = -8; k <= 8; k++) {
            double m = m_best + (double)k * 0.25;
            float s = score24_tmpl(d, m, d->tmpl24_pre[which_best],
                                   d->tmpl24_pre_e[which_best]);
            if (s > s_pre) {
                s_pre = s;
                m_pre = m;
            }
        }
        if (s_pre > s_best + 0.02f) {
            s_best = s_pre;
            m_best = m_pre;
            lead0 = 1;
        }
    }

    /* A noise peak half a second off the decision line is not a frame.
     * Arming it blanks the real preamble. Both the 16-bit peak and the
     * 24-bit start have to miss the line; a late image of a real frame
     * is close to the line on one of them. */
    if (d->dec_n >= 4) {
        double period = (d->dec_period > 1.0) ? d->dec_period : 3000.0;
        int slot = (int)llround((m_best - d->dec_epoch) / period);
        double pred = d->dec_epoch + (double)slot * period;
        if (fabs(m_best - pred) > 80.0 && fabs(d->span_best_m - pred) > 80.0) {
            /* The plateau itself is not this slot. Drop it so the real
             * preamble, a few hundred milliseconds later, can still arm. */
            d->frame_on = 0;
            d->frame_adj = 1;
            d->freq_hold = 0;
            d->blank_until_bb = d->bb_count + 80;
            clear_burst(d);
            return;
        }
    }

    /* Each ramp is scored at the lag that lines its edge up with the
     * 19 ms pattern: half of (19 - ramp) milliseconds later. t0 is that
     * template's start, not the end of the edge. */
    for (i = 0; i < 3; i++) {
        double pred = 0.5 * (19.0 - (double)ramps[i]);
        float best = -1.0f;
        double bm = m_best + pred;
        for (k = -8; k <= 8; k++) {
            double m = m_best + pred + (double)k * 0.25;
            float s = ramp_bank_at(d, m, i);
            if (s > best) {
                best = s;
                bm = m;
            }
        }
        sc[i] = best;
        ml[i] = bm;
    }
    pick = 2;
    /* A weak peak is about to be snapped onto the decision line, which
     * is the ramp start. Moving to a shorter template and sampling
     * earlier would then sit on the edge of a real 19 ms ramp. */
    if (rmax >= 0.90f) {
        /* Ramp 1 moves the sample to mid-bit. A false pick there closes
         * the eye of a real 19 ms edge, so it has to win by more. */
        if (sc[0] > sc[2] + 0.06f && sc[0] > sc[pick])
            pick = 0;
        if (sc[1] > sc[2] + ramp_margin && sc[1] > sc[pick])
            pick = 1;
    }
    d->frame_ramp_ms = ramps[pick];
    m_final = ml[pick];
    /* Same bit as the acquisition peak: the 16-bit parabola is the
     * timing the rest of the demod was built around. The 24-bit result
     * is used when it moved us onto a different bit (the 0x680C image). */
    if (ramps[pick] == 19 && fabs(m_best - d->span_best_m) <= 2.0 && !lead0) {
        double polished = refine_peak(d, d->span_best_m);
        if (polished >= 0.0)
            m_final = polished;
    } else if (ramps[pick] == 19) {
        m_final = refine_score24(d, m_best, which_best, lead0);
    }
    /* The plateau arm already froze the carrier. A couple of milliseconds
     * is the same bit, and moving it changes the samples the trim was
     * built around. A shorter ramp is a real correction. So is a 24-bit
     * start that beats the armed bit by more than the noise, which is
     * how 0x680C leaves its one-bit-late image. */
    d->frame_adj = 1;
    {
        int relocate = (ramps[pick] != 19);
        float D = 0.0f;
        float pref = 0.0f;

        if (!relocate && fabs(m_final - d->frame_m0) > 2.0) {
            double ad = fabs(m_final - d->frame_m0);
            float s_arm = lead0
                ? score24_tmpl(d, d->frame_m0, d->tmpl24_pre[which_best],
                               d->tmpl24_pre_e[which_best])
                : score24_at(d, d->frame_m0, which_best);
            /* One bit, and a weak peak: the carrier was frozen on the
             * plateau. Moving the sample by that one bit is what turns a
             * CNR 10 frame into a different valid codeword. A 0x680C image
             * is two bits away and still moves. */
            if (s_best > s_arm + 0.08f && !(ad < 28.0 && rmax < 0.80f))
                relocate = 1;
        }
        if (relocate) {
            d->frame_soft = 1;
            d->frame_ramp_ms = ramps[pick];
            d->dec_last_peak = m_final;
            d->dec_peak_rho = rmax;
            m_final = dec_predict(d, m_final);
            if (d->dec_n >= 2) {
                double period = (d->dec_period > 1.0) ? d->dec_period : 3000.0;
                d->dec_forced_slot = (int)llround((m_final - d->dec_epoch) / period);
            }
            estimate_depth(d, m_final, &D, &pref);
            d->frame_m0 = m_final;
            d->frame_D = D;
            d->frame_phi_ref = pref;
            d->frame_n0 = m_to_n(d, m_final);
            d->frame_q16 = q16_at(d->frame_n0);
        }
    }
    clear_burst(d);
}

/* Arm from the 16-bit plateau at the historical moment, so the carrier
 * trim that runs for the rest of the frame is the one the bit decisions
 * were tuned against. The 24-bit score may move t0 afterwards. */
static void arm_plateau(eczas_demod_t *d)
{
    int i;
    float rmax = 0.0f;
    int best = -1;
    double m_plat;

    if (d->n_cand <= 0 || d->frame_on)
        return;
    for (i = 0; i < d->n_cand; i++) {
        if (d->cand[i].rho > rmax)
            rmax = d->cand[i].rho;
    }
    {
        float need = 0.64f;
        if (d->dec_n >= 4 && rmax >= 0.58f) {
            double period = (d->dec_period > 1.0) ? d->dec_period : 3000.0;
            double slotf = (d->cand[0].m0 - d->dec_epoch) / period;
            int slot = (int)llround(slotf);
            double pred = d->dec_epoch + (double)slot * period;
            int j;
            for (j = 0; j < d->n_cand; j++) {
                if (d->cand[j].rho < rmax - 0.02f)
                    continue;
                if (fabs(d->cand[j].m0 - pred) < 30.0)
                    need = 0.58f;
            }
        }
        if (rmax < need) {
            clear_burst(d);
            d->freq_hold = 0;
            return;
        }
    }
    for (i = 0; i < d->n_cand; i++) {
        if (!d->cand[i].used || d->cand[i].rho < rmax - 0.045f)
            continue;
        if (best < 0 || d->cand[i].m0 < d->cand[best].m0)
            best = i;
    }
    if (best < 0) {
        clear_burst(d);
        d->freq_hold = 0;
        return;
    }
    if (d->dec_n >= 2) {
        double period = (d->dec_period > 1.0) ? d->dec_period : 3000.0;
        int slot = (int)llround((d->cand[best].m0 - d->dec_epoch) / period);
        double pred = d->dec_epoch + (double)slot * period;
        if (d->cand[best].m0 - pred > 10.0) {
            int alt = -1;
            for (i = 0; i < d->n_cand; i++) {
                if (!d->cand[i].used || d->cand[i].rho < 0.70f)
                    continue;
                if (fabs(d->cand[i].m0 - pred) > 12.0)
                    continue;
                if (alt < 0 || d->cand[i].rho > d->cand[alt].rho)
                    alt = i;
            }
            if (alt >= 0)
                best = alt;
        }
    }
    m_plat = refine_peak(d, d->cand[best].m0);
    if (m_plat < 0.0) {
        clear_burst(d);
        d->freq_hold = 0;
        return;
    }
    /* A peak a tenth of a second off a settled line is not this slot.
     * Arming it holds the receiver across the real preamble. */
    if (d->dec_n >= 4) {
        double period = (d->dec_period > 1.0) ? d->dec_period : 3000.0;
        int slot = (int)llround((m_plat - d->dec_epoch) / period);
        double pred = d->dec_epoch + (double)slot * period;
        if (fabs(m_plat - pred) > 80.0) {
            clear_burst(d);
            d->freq_hold = 0;
            d->blank_until_bb = d->bb_count + 80;
            return;
        }
    }
    d->dec_last_peak = m_plat;
    d->dec_peak_rho = rmax;
    m_plat = dec_predict(d, m_plat);
    if (d->dec_n >= 2) {
        double period = (d->dec_period > 1.0) ? d->dec_period : 3000.0;
        d->dec_forced_slot = (int)llround((m_plat - d->dec_epoch) / period);
    }
    d->n_cand = 0;
    arm_frame(d, m_plat);
}

static void note_candidate(eczas_demod_t *d, double m0, float rho)
{
    int i;

    if (d->n_cand == 0) {
        d->span_best_m = m0;
        d->span_rmax = rho;
        d->span_line_rho = 0.0f;
        d->span_best_bb = d->bb_count;
        d->cand_first_bb = d->bb_count;
    } else {
        if (rho >= d->span_rmax) {
            d->span_rmax = rho;
            d->span_best_m = m0;
            d->span_best_bb = d->bb_count;
        }
    }
    if (d->dec_n >= 4) {
        double period = (d->dec_period > 1.0) ? d->dec_period : 3000.0;
        int slot = (int)llround((m0 - d->dec_epoch) / period);
        double pred = d->dec_epoch + (double)slot * period;
        if (fabs(m0 - pred) < 30.0 && rho > d->span_line_rho)
            d->span_line_rho = rho;
    }
    d->cand_last_bb = d->bb_count;
    if (d->n_cand >= ECZAS_DEMOD_CANDS) {
        arm_plateau(d);
        if (d->frame_on)
            return;
        d->n_cand = ECZAS_DEMOD_CANDS - 1;
    }
    i = d->n_cand++;
    d->cand[i].used = 1;
    d->cand[i].rho = rho;
    d->cand[i].m0 = m0;
    d->cand[i].chain = 0;
}

static void track_sample(eczas_demod_t *d, float I, float Q, int64_t m)
{
    float amp = sqrtf(I * I + Q * Q);
    float ph = atan2f(Q, I);
    float dp, f_inst;
    float gate;
    int idle;

    if (d->amp_avg <= 0.0f)
        d->amp_avg = amp;
    else
        d->amp_avg += 0.005f * (amp - d->amp_avg);
    gate = 0.25f * d->amp_avg;

    if (!d->have_prev_phase) {
        d->prev_phase = ph;
        d->have_prev_phase = 1;
        return;
    }
    dp = wrapf(ph - d->prev_phase);
    d->prev_phase = ph;
    f_inst = dp * (1000.0f / (2.0f * (float)M_PI));
    d->f_avg += 0.008f * (f_inst - d->f_avg);

    if (amp < gate && d->track == TR_PLL && d->pullin <= 0)
        idle = 0;
    else
        idle = 1;

    if (d->track == TR_FLL) {
        float beta = 0.006f;
        if (amp > gate * 0.5f) {
            set_freq(d, d->f_nco + beta * d->f_avg);
            d->f_base = d->f_nco;
        }
        if (fabsf(d->f_avg) < 0.35f)
            d->fll_ok_run++;
        else
            d->fll_ok_run = 0;
        if (d->fll_ok_run > 120 && m > 200) {
            eczas_loop_coeff_t wide;
            d->track = TR_PLL;
            d->pll_integ = (d->f_nco - d->cfg.f_if_hz) * (2.0f * (float)M_PI);
            d->f_base = d->f_nco;
            d->pullin = 400;
            eczas_loop_coeff(6.0f, ECZAS_PLL_ZETA, &wide);
            d->kp_wide = wide.kp;
            d->ki_wide = wide.ki;
        }
        return;
    }

    /* PLL. Frozen from the first hint of a preamble until the frame ends. */
    if (d->frame_on || d->freq_hold)
        return;

    {
        float perr = wrapf(ph);
        float kp, ki;
        int allow;

        if (d->pullin > 0) {
            d->pullin--;
            kp = d->kp_wide;
            ki = d->ki_wide;
            allow = amp > gate * 0.4f;
            if (d->pullin == 0)
                d->pll_ready = 1;
        } else {
            kp = d->kp;
            ki = d->ki;
            /* Preamble "0" is near -20°. Gating it out keeps the loop
             * from warping the triangle before the carrier is frozen,
             * which was moving the reported t0 by several tenths of a
             * millisecond. A phase that sits outside the gate with no
             * frequency error is pulled back in below. */
            allow = fabsf(perr) < 0.28f && amp > gate;
            if (fabsf(perr) > 0.6f)
                d->phase_stuck++;
            else
                d->phase_stuck = 0;
            if (d->phase_stuck > 50 && fabsf(d->f_avg) < 0.4f)
                allow = amp > gate;
            if (allow)
                d->pll_ready = 1;
        }
        /* A spinning phase makes the gated detector average to zero, so
         * once the phase has left the lock point a small frequency error
         * never comes back on its own. Nudge from the discriminator.
         * A locked carrier stays inside 0.5 rad, so this does not run
         * on a clean idle tone. */
        if (d->pullin <= 0 && amp > gate * 0.5f && fabsf(perr) > 0.5f) {
            d->pll_integ += 0.0015f * d->f_avg * (2.0f * (float)M_PI);
            d->f_base = d->cfg.f_if_hz + d->pll_integ / (2.0f * (float)M_PI);
            if (!allow)
                set_freq(d, d->f_base);
        }
        if (!allow && amp > gate && fabsf(d->f_avg) > 2.0f)
            d->reacq++;
        else
            d->reacq = 0;
        if (d->reacq > 100) {
            set_freq(d, d->f_nco + 0.02f * d->f_avg);
            d->pll_integ = (d->f_nco - d->cfg.f_if_hz) * (2.0f * (float)M_PI);
            d->f_base = d->f_nco;
            d->reacq = 0;
        }
        if (allow && idle) {
            float w, f;
            d->pll_integ += ki * perr * 0.001f;
            if (d->pll_integ > 2.0f * (float)M_PI * d->cfg.acq_hz)
                d->pll_integ = 2.0f * (float)M_PI * d->cfg.acq_hz;
            if (d->pll_integ < -2.0f * (float)M_PI * d->cfg.acq_hz)
                d->pll_integ = -2.0f * (float)M_PI * d->cfg.acq_hz;
            w = d->pll_integ + kp * perr;
            f = d->cfg.f_if_hz + w / (2.0f * (float)M_PI);
            d->f_base = d->cfg.f_if_hz + d->pll_integ / (2.0f * (float)M_PI);
            set_freq(d, f);

            if (d->pll_ready && fabsf(perr) < 0.30f) {
                d->cnr_i += I;
                d->cnr_q += Q;
                d->cnr_p += I * I + Q * Q;
                d->cnr_n++;
                d->ph_sum += perr;
                d->ph_sum2 += perr * perr;
                d->ph_n++;
            }
        }
        if (d->pll_ready && fabsf(perr) < 0.4f) {
        d->drift_timer++;
        if (d->drift_timer >= 100) {
            int i = d->drift_i;
            int oldest;
            d->drift_timer = 0;
            d->drift_f[i] = d->f_nco;
            d->drift_t[i] = (float)m * 0.001f;
            d->drift_i = (i + 1) % 40;
            if (d->drift_n < 40)
                d->drift_n++;
            /* Slope across the buffered lock, not a fit that can latch
             * onto the acquisition transient. */
            oldest = (d->drift_n < 40) ? 0 : d->drift_i;
            if (d->drift_n >= 8) {
                float dt = d->drift_t[i] - d->drift_t[oldest];
                float inst;
                if (dt > 0.5f) {
                    inst = (d->drift_f[i] - d->drift_f[oldest]) / dt;
                    if (inst > 0.5f)
                        inst = 0.5f;
                    if (inst < -0.5f)
                        inst = -0.5f;
                    d->drift_hz_s += 0.4f * (inst - d->drift_hz_s);
                }
            }
        }
    }
    }
}

static void bb_step(eczas_demod_t *d, float I, float Q, float Iw, float Qw)
{
    int64_t m = d->bb_count;
    float ph = atan2f(Q, I);
    const int mask = ECZAS_DEMOD_PHASE_RING - 1;

    d->phase_ring[(int)(m & mask)] = ph;
    d->phase_wide[(int)(m & mask)] = atan2f(Qw, Iw);
    /* CIC sample the wide FIR is centered on. frame_m0 is in that FIR
     * time base, so the metric lines up with t0 without a second delay. */
    {
        int nt = ECZAS_LPF_TAPS;
        int center = d->fir_pos_w - 1 - (int)d->gd_fir;
        float ci, cq;
        while (center < 0)
            center += nt;
        ci = d->fir_zw[0][center];
        cq = d->fir_zw[1][center];
        d->obs_i[(int)(m & mask)] = ci;
        d->obs_q[(int)(m & mask)] = cq;
        d->amp_wide[(int)(m & mask)] = sqrtf(ci * ci + cq * cq);
    }
    d->bb_count = m + 1;

    if (m > 60)
        track_sample(d, I, Q, m);

    if (d->frame_on) {
        double target_dcd;
        double target_end;
        /* Discriminator trim. Alternating bits average to zero slope,
         * so a slow trim follows carrier drift and not the triangle.
         * The fitted slope is applied as well; together they keep the
         * phase inside the decision-directed loop's pull-in. */
        {
            const float g = 0.0008f;
            float trim = g * d->f_avg;
            float cap = 0.5f * g;
            if (trim > cap)
                trim = cap;
            if (trim < -cap)
                trim = -cap;
            d->frame_f_freeze += trim;
        }
        {
            float dt = (float)((double)m - d->frame_m_freeze) * 0.001f;
            set_freq(d, d->frame_f_freeze + d->frame_drift * dt);
        }
        /* The marker is 160 ms after the 16-bit peak. Hold the bit
         * decisions until that score has had a chance to move t0.
         * The carrier trim above already started with the plateau. */
        if (!d->frame_adj) {
            resolve_candidates(d);
            if (!d->frame_on)
                return;
            if (!d->frame_adj && (double)m > d->frame_m0 + 700.0)
                d->frame_adj = 1;
            if (!d->frame_adj)
                return;
        }
        target_dcd = d->frame_m0 + 23.0 * 20.0 + 19.5;
        target_end = d->frame_m0 + 95.0 * 20.0 + 19.5;
        if (d->frame_dcd == 0 && (double)m >= target_dcd + 1.0) {
            int mk;
            {
                int pass, best_pass = 0, best_d = 8;
                /* Exact 0x60 fails when a single marker bit is wrong, and
                 * the correlation peak can sit a few bits early. The
                 * shift whose marker is closest to 0x60 or 0x1F is t0.
                 * Those two bytes are 7 bits apart, so one error cannot
                 * confuse them. */
                static const double shift_ms[9] = {
                    0.0, -20.0, 20.0, -40.0, 40.0, -60.0, 60.0, -80.0, 80.0
                };
                for (pass = 0; pass < 9; pass++) {
                    int mk2 = marker_at(d, d->frame_m0 + shift_ms[pass]);
                    int x60 = mk2 ^ 0x60;
                    int x1f = mk2 ^ 0x1F;
                    int d60 = 0, d1f = 0, dist;
                    while (x60) { d60 += x60 & 1; x60 >>= 1; }
                    while (x1f) { d1f += x1f & 1; x1f >>= 1; }
                    dist = (d60 < d1f) ? d60 : d1f;
                    if (dist < best_d) {
                        best_d = dist;
                        best_pass = pass;
                    }
                }
                /* The correlation peak is already the preamble start. Moving
                 * to a shift whose marker merely looks closer invents an
                 * 80 ms error whenever one marker bit is flipped, and that
                 * costs more frames than it saves. Keep the shift only when
                 * the current marker is unrecognisable and the alternative
                 * is exact. */
                mk = marker_at(d, d->frame_m0);
                if (best_pass != 0 && best_d == 0) {
                    int cur60 = mk ^ 0x60;
                    int cur1f = mk ^ 0x1F;
                    int cd60 = 0, cd1f = 0, cd;
                    while (cur60) { cd60 += cur60 & 1; cur60 >>= 1; }
                    while (cur1f) { cd1f += cur1f & 1; cur1f >>= 1; }
                    cd = (cd60 < cd1f) ? cd60 : cd1f;
                    if (cd > 2) {
                        double alt = d->frame_m0 + shift_ms[best_pass];
                        float D = 0.0f;
                        float pref = 0.0f;
                        d->frame_m0 = alt;
                        estimate_depth(d, alt, &D, &pref);
                        d->frame_D = D;
                        d->frame_phi_ref = pref;
                        d->frame_n0 = m_to_n(d, alt);
                        d->frame_q16 = q16_at(d->frame_n0);
                        mk = marker_at(d, d->frame_m0);
                    }
                }
            }
            if (mk == 0x60) {
                d->frame_dcd = 1;
                on_dcd(d, 1, d->frame_n0 + 0.48 * (double)d->cfg.fs_in);
            } else if (mk == 0x1F) {
                d->frame_dcd = -1;
            } else {
                /* One flipped marker bit must not throw the frame away.
                 * Chase retries it when its margin is low. A recognized
                 * 0x60 that still fails validation is emitted unrepaired;
                 * any other failed decode is not reported. */
                d->frame_dcd = 0;
            }
        }
        if ((double)m >= target_end + 1.0) {
            int dcd = d->frame_dcd;
            emit_frame(d);
            if (dcd == 1)
                on_dcd(d, 0, d->frame_n0 + 1.92 * (double)d->cfg.fs_in);
            d->frame_on = 0;
            d->freq_hold = 0;
            d->blank_until_bb = m + 250;
            d->n_cand = 0;
        }
        return;
    }

    if (m < d->blank_until_bb)
        return;
    if (m < ECZAS_DEMOD_TMPL + 30)
        return;


    {
        double m0 = (double)m - (double)(ECZAS_DEMOD_TMPL - 1);
        float rho = d->rho_prev;
        float ar;
        /* Full correlation is the expensive step. An 8 ms grid still lands
         * inside the fine search, which is what the 10 s hour budget needs. */
        if ((m & 7) != 0) {
            ar = fabsf(d->rho_prev);
        } else {
            rho = corr_at(d, m0);
            ar = fabsf(rho);
        }
        if (!d->freq_hold && ar > 0.55f && d->pll_ready) {
            d->freq_hold = 1;
            d->f_hold = d->f_base;
            /* The integrator lags a frequency ramp by about a second.
             * Put that lag back so the frozen carrier is the true one. */
            if (d->drift_n >= 8)
                d->f_hold += d->drift_hz_s * 1.4f;
            d->hold_bb = m;
        }
        if (d->freq_hold)
            set_freq(d, d->f_hold);
        if (d->freq_hold && d->n_cand == 0 && ar < 0.40f)
            d->freq_hold = 0;
        if (d->freq_hold && d->n_cand == 0 && m > d->hold_bb + 800)
            d->freq_hold = 0;
        if ((m & 7) == 0) {
            if (d->rho_have >= 2) {
                float ar1 = fabsf(d->rho_prev);
                float ar0 = fabsf(d->rho_prev2);
                if (ar1 > 0.58f && ar1 >= ar && ar1 >= ar0 && (ar1 > ar || ar1 > ar0))
                    note_candidate(d, m0 - 8.0, ar1);
            }
            d->rho_prev2 = d->rho_prev;
            d->rho_prev = rho;
            if (d->rho_have < 2)
                d->rho_have++;
        }
        if (d->n_cand > 0 && m > d->cand_last_bb + 45)
            arm_plateau(d);
    }
}

static void emit_stats(eczas_demod_t *d)
{
    eczas_demod_stats_t st;
    float rms;
    float prms = 0.0f;

    memset(&st, 0, sizeof st);
    if (d->cnr_n >= 40)
        d->last_cnr_db = current_cnr(d);
    st.cnr_db = d->last_cnr_db;
    if (d->ph_n > 10) {
        float mean = d->ph_sum / (float)d->ph_n;
        float v = d->ph_sum2 / (float)d->ph_n - mean * mean;
        if (v < 0.0f)
            v = 0.0f;
        prms = sqrtf(v) * (180.0f / (float)M_PI);
    }
    st.phase_rms_deg = prms;
    st.f_if_hz = d->f_nco;
    if (d->adc_n > 0) {
        rms = sqrtf(d->adc_sq / (float)d->adc_n) * 32768.0f;
        st.adc_rms = rms;
    }
    st.adc_min = d->adc_min;
    st.adc_max = d->adc_max;
    st.locked = (d->track == TR_PLL && d->pll_ready) ? 1 : 0;
    st.sample_q16 = q16_at((double)d->in_count);
    if (d->on_stats)
        d->on_stats(d->user, &st);

    d->cnr_i = d->cnr_q = d->cnr_p = 0.0f;
    d->cnr_n = 0;
    d->ph_sum = d->ph_sum2 = 0.0f;
    d->ph_n = 0;
    d->adc_sq = 0.0f;
    d->adc_n = 0;
    d->adc_min = 32767;
    d->adc_max = -32768;
}

/* pat: 0 = 16-bit 0x5555, 1 = 0x5555|0x60, 2 = 0x5555|0x1F.
 * Buffers are static: a 24-bit ideal[] is larger than the ESP32 main
 * task stack that calls eczas_demod_init. Init is single-threaded. */
static int template_bit(int pat, int k)
{
    if (k < 16)
        return (0x5555 >> (15 - k)) & 1;
    if (pat == 1)
        return (0x60 >> (7 - (k - 16))) & 1;
    return (0x1F >> (7 - (k - 16))) & 1;
}

static void fill_template(const float *fir, int nbits, int ramp, int pat,
                          int lead_bit, float *dst, float *energy)
{
    enum { LEAD = 80, TAIL = 40 };
    static float ideal[LEAD + ECZAS_DEMOD_TMPL24 + TAIL];
    static float zi[ECZAS_LPF_TAPS];
    static float zq[ECZAS_LPF_TAPS];
    float phase = 0.0f;
    float mean = 0.0f;
    const float depth = 0.62832f;
    int n = nbits * ECZAS_BIT_MS;
    int i, k, s;

    /* Ideal phase, then the same FIR the signal sees, so the correlator
     * is matched to the rounded triangle rather than to a sharp ramp.
     * A sharp template makes a broad, noisy peak. t0 is sample 0, the
     * start of the first ramp, not the end of it. */
    if (nbits < 1)
        nbits = 1;
    if (n > ECZAS_DEMOD_TMPL24)
        n = ECZAS_DEMOD_TMPL24;
    if (ramp < 1)
        ramp = 1;
    phase = lead_bit ? 0.0f : -depth;
    for (i = 0; i < LEAD; i++)
        ideal[i] = phase;
    for (k = 0; k < nbits; k++) {
        float target = template_bit(pat, k) ? 0.0f : -depth;
        for (s = 0; s < ECZAS_BIT_MS; s++) {
            float p;
            if (s < ramp && phase != target)
                p = phase + (target - phase) * ((float)s / (float)ramp);
            else
                p = target;
            ideal[LEAD + k * ECZAS_BIT_MS + s] = p;
        }
        phase = target;
    }
    for (i = 0; i < TAIL; i++)
        ideal[LEAD + n + i] = phase;
    memset(zi, 0, sizeof zi);
    memset(zq, 0, sizeof zq);
    for (i = 0; i < LEAD + n + TAIL; i++) {
        float si = 0.0f, sq = 0.0f;
        int p, t;
        zi[0] = cosf(ideal[i]);
        zq[0] = sinf(ideal[i]);
        /* Rotate the delay line: newest at index 0 after we shift. */
        p = 0;
        for (t = 0; t < ECZAS_LPF_TAPS; t++) {
            si += fir[t] * zi[p];
            sq += fir[t] * zq[p];
            p++;
            if (p == ECZAS_LPF_TAPS)
                p = 0;
        }
        /* Shift delay line toward higher indices. */
        for (t = ECZAS_LPF_TAPS - 1; t > 0; t--) {
            zi[t] = zi[t - 1];
            zq[t] = zq[t - 1];
        }
        if (i >= LEAD + (ECZAS_LPF_TAPS - 1) / 2) {
            int idx = i - (LEAD + (ECZAS_LPF_TAPS - 1) / 2);
            if (idx < n)
                dst[idx] = atan2f(sq, si);
        }
    }
    for (k = 0; k < n; k++)
        mean += dst[k];
    mean /= (float)n;
    *energy = 0.0f;
    for (k = 0; k < n; k++) {
        dst[k] -= mean;
        *energy += dst[k] * dst[k];
    }
}

static void build_template(eczas_demod_t *d)
{
    static const int ramps[3] = {1, 10, 19};
    int i;

    /* Hot path. One 19 ms preamble, narrow FIR, every 8 ms. */
    fill_template(d->fir_h, ECZAS_PREAMBLE_BITS, 19, 0, 1, d->tmpl, &d->tmpl_energy);
    for (i = 0; i < 3; i++)
        fill_template(d->fir_hw, ECZAS_PREAMBLE_BITS, ramps[i], 0, 1,
                      d->tmpl_ramp[i], &d->tmpl_ramp_e[i]);
    fill_template(d->fir_h, 24, 19, 1, 1, d->tmpl24[0], &d->tmpl24_e[0]);
    fill_template(d->fir_h, 24, 19, 2, 1, d->tmpl24[1], &d->tmpl24_e[1]);
    fill_template(d->fir_h, 24, 19, 1, 0, d->tmpl24_pre[0], &d->tmpl24_pre_e[0]);
    fill_template(d->fir_h, 24, 19, 2, 0, d->tmpl24_pre[1], &d->tmpl24_pre_e[1]);
}

void eczas_demod_config_init(eczas_demod_config_t *cfg)
{
    if (!cfg)
        return;
    memset(cfg, 0, sizeof *cfg);
    cfg->fs_in = ECZAS_FS_DEFAULT_HZ;
    cfg->f_if_hz = ECZAS_IF_DEFAULT_HZ;
    cfg->acq_hz = ECZAS_ACQ_DEFAULT_HZ;
    cfg->lpf_hz = ECZAS_LPF_DEFAULT_HZ;
    cfg->mode = ECZAS_DEMOD_BOTH;
}

int eczas_demod_init(eczas_demod_t *d, const eczas_demod_config_t *cfg,
                     eczas_demod_on_dcd_fn on_dcd_fn,
                     eczas_demod_on_frame_fn on_frame,
                     eczas_demod_on_stats_fn on_stats,
                     void *user)
{
    eczas_loop_coeff_t lp, dd;
    float r;

    if (!d || !cfg)
        return -1;
    if (cfg->fs_in < 1000 || cfg->fs_in > ECZAS_R_MAX * 1000 || (cfg->fs_in % 1000) != 0)
        return -1;
    if (!(cfg->f_if_hz > 0.0f) || !(cfg->acq_hz > 0.0f))
        return -1;
    if (!(cfg->lpf_hz >= 10.0f) || !(cfg->lpf_hz < 450.0f))
        return -1;
    if (cfg->mode != ECZAS_DEMOD_COHERENT && cfg->mode != ECZAS_DEMOD_DIFFERENTIAL
        && cfg->mode != ECZAS_DEMOD_BOTH)
        return -1;

    memset(d, 0, sizeof *d);
    d->cfg = *cfg;
    d->R = cfg->fs_in / 1000;
    d->inv_fs = 1.0f / (float)cfg->fs_in;
    r = expf(-2.0f * (float)M_PI * ECZAS_DC_FC_HZ * d->inv_fs);
    d->dc_r = r;
    eczas_nco_table(d->nco_tab);
    d->f_nco = cfg->f_if_hz;
    d->f_base = cfg->f_if_hz;
    set_freq(d, cfg->f_if_hz);

    d->cic_inv_r = 1.0f / (float)d->R;
    d->gd_cic = 2.0f * (float)(d->R - 1);
    d->gd_fir = (float)((ECZAS_LPF_TAPS - 1) / 2);
    eczas_fir_design_lowpass(d->fir_h, ECZAS_LPF_TAPS, (float)ECZAS_BB_HZ, cfg->lpf_hz);
    d->fir_enbw_hz = eczas_fir_enbw_hz(d->fir_h, ECZAS_LPF_TAPS, (float)ECZAS_BB_HZ);
    /* Timing filter. Wide enough that a 19 ms ramp still has a sharp
     * correlation peak, narrow enough that the peak is not noise. */
    eczas_fir_design_lowpass(d->fir_hw, ECZAS_LPF_TAPS, (float)ECZAS_BB_HZ, 180.0f);

    eczas_loop_coeff(ECZAS_PLL_BL_HZ, ECZAS_PLL_ZETA, &lp);
    eczas_loop_coeff(ECZAS_DD_BL_HZ, ECZAS_PLL_ZETA, &dd);
    d->kp = lp.kp;
    d->ki = lp.ki;
    d->kp_wide = lp.kp;
    d->ki_wide = lp.ki;
    d->dd_kp = dd.kp;
    d->dd_ki = dd.ki;

    build_template(d);
    d->frame_ramp_ms = 19;
    d->adc_min = 32767;
    d->adc_max = -32768;
    d->dec_forced_slot = -1000000;
    d->dec_period = 3000.0;
    d->grid_period = 3.0 * (double)cfg->fs_in;
    d->next_stats_in = cfg->fs_in;
    d->on_dcd = on_dcd_fn;
    d->on_frame = on_frame;
    d->on_stats = on_stats;
    d->user = user;
    return 0;
}

void eczas_demod_process(eczas_demod_t *d, const int16_t *x, size_t n)
{
    size_t i;

    if (!d || !x || n == 0)
        return;

    for (i = 0; i < n; i++) {
        float xf, y, s, c, I, Q;
        int ch, st;
        int16_t sv = x[i];

        if (sv < d->adc_min)
            d->adc_min = sv;
        if (sv > d->adc_max)
            d->adc_max = sv;
        xf = (float)sv * (1.0f / 32768.0f);
        y = xf - d->dc_x1 + d->dc_r * d->dc_y1;
        d->dc_x1 = xf;
        d->dc_y1 = y;
        /* AC level after the DC block. The raw code carries the ADC
         * mid-scale bias, which would otherwise dominate adc_rms.
         * adc_min and adc_max stay the raw codes. */
        d->adc_sq += y * y;
        d->adc_n++;

        s = nco_sin(d, d->nco_phase);
        c = nco_sin(d, d->nco_phase + 0x40000000u);
        d->nco_phase += d->nco_step;
        I = y * c;
        Q = -y * s;

        for (st = 0; st < 4; st++) {
            I = ma_push(&d->ma[0][st], I, d->R) * d->cic_inv_r;
            Q = ma_push(&d->ma[1][st], Q, d->R) * d->cic_inv_r;
        }
        d->cic_count++;
        if (d->cic_count >= d->R) {
            float If, Qf, Iw, Qw;
            d->cic_count = 0;
            /* Re-sum occasionally. Doing it on every dump costs as much
             * as the moving average itself and is only there to stop a
             * slow float drift of the running sum. */
            d->cic_resync++;
            if (d->cic_resync >= 64) {
                d->cic_resync = 0;
                for (ch = 0; ch < 2; ch++) {
                    for (st = 0; st < 4; st++)
                        ma_resync(&d->ma[ch][st], d->R);
                }
            }
            fir_push(d, I, Q, &If, &Qf);
            fir_push_w(d, I, Q, &Iw, &Qw);
            bb_step(d, If, Qf, Iw, Qw);
        }

        d->in_count++;
        if (d->in_count >= d->next_stats_in) {
            emit_stats(d);
            d->next_stats_in += d->cfg.fs_in;
        }
    }
    /* Frames leave in grid_emit at the sample where the frame ends.
     * A chunk boundary must not change that t0 or those bytes. */
}
