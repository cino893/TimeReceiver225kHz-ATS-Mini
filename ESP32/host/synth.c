#include "synth.h"

#include "prng.h"

#include "eczas/crc.h"
#include "eczas/frame.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SYN_BIT_S 0.020
#define SYN_FRAME_BITS 96
#define SYN_PRE_BITS 16
#define SYN_MAX_BITS (SYN_FRAME_BITS + SYN_PRE_BITS)
#define SYN_EPOCH 946684800LL

typedef struct syn_frame {
    double t0;
    double mod_start;
    double mod_end;
    double depth_rad;
    double ramp_s;
    int64_t unix_sec;
    int nbits;
    int slip_at;
    int preamble;
    int decoy;
    int leap;
    int8_t bit[SYN_MAX_BITS];
    uint8_t bytes[12];
    int n_err;
    char err[ECZAS_TRUTH_MAX_ERR][24];
} syn_frame_t;

typedef struct biquad {
    float b0, b1, b2, a1, a2;
    float x1, x2, y1, y2;
} biquad_t;

void eczas_synth_err_init(eczas_synth_err_t *e)
{
    memset(e, 0, sizeof *e);
    e->bit_slip = -1;
}

void eczas_synth_config_init(eczas_synth_config_t *cfg)
{
    memset(cfg, 0, sizeof *cfg);
    cfg->fs = 8000.0;
    cfg->f_if = 988.7;
    /* 2026-11-30T10:29:59Z so the first eligible slot is 10:30:00Z. */
    cfg->start_unix = 1796034599LL;
    cfg->duration_s = 6.0;
    cfg->depth_deg = 36.0;
    cfg->ramp_ms = 19.0;
    cfg->cnr_db = 40.0;
    cfg->image_dbc = -30.0;
    cfg->seed = 1;
    cfg->rx = ECZAS_RX_DSB;
    cfg->slots = ECZAS_SLOT_FIRST;
    cfg->tz = 1;
}

static int64_t q16_from_sample(double sample)
{
    return (int64_t)llround(sample * 65536.0);
}

static int push_err(syn_frame_t *f, const char *text)
{
    size_t n;

    if (f->n_err >= ECZAS_TRUTH_MAX_ERR)
        return -1;
    n = strlen(text);
    if (n >= sizeof f->err[0])
        n = sizeof f->err[0] - 1;
    memcpy(f->err[f->n_err], text, n);
    f->err[f->n_err][n] = 0;
    f->n_err++;
    return 0;
}

static int frame_bit_from_bytes(const uint8_t b[12], int k)
{
    return (b[k >> 3] >> (7 - (k & 7))) & 1;
}

static void flip_on_air_bit(uint8_t b[12], int k)
{
    int bi = k >> 3;
    int bo = 7 - (k & 7);

    b[bi] = (uint8_t)(b[bi] ^ (uint8_t)(1u << bo));
}

static void corrupt_rs(uint8_t frame[12], int nerr)
{
    uint8_t cw[15];
    int i;

    if (nerr <= 0)
        return;
    if (nerr > 15)
        nerr = 15;
    eczas_frame_extract_cw(frame, cw);
    for (i = 0; i < nerr; i++)
        cw[i] = (uint8_t)((cw[i] ^ 0x1) & 0xF);
    eczas_frame_insert_cw(frame, cw);
}

static void corrupt_crc(uint8_t frame[12])
{
    frame[11] = (uint8_t)(frame[11] ^ 0xFFu);
    if (eczas_crc8(frame + 3, 5) == frame[11])
        frame[11] = (uint8_t)(frame[11] ^ 0x01u);
}

static void apply_err(syn_frame_t *f, const eczas_synth_err_t *err)
{
    int i;
    char buf[24];

    if (!err)
        return;
    if (err->rs_errors > 0) {
        corrupt_rs(f->bytes, err->rs_errors);
        snprintf(buf, sizeof buf, "rs_errors:%d", err->rs_errors);
        push_err(f, buf);
    }
    for (i = 0; i < err->n_flip && i < ECZAS_SYNTH_MAX_FLIPS; i++) {
        int bit = err->flip_bits[i];

        if (bit < 0 || bit >= SYN_FRAME_BITS)
            continue;
        flip_on_air_bit(f->bytes, bit);
        snprintf(buf, sizeof buf, "flip:%d", bit);
        push_err(f, buf);
    }
    if (err->bad_crc) {
        corrupt_crc(f->bytes);
        push_err(f, "bad_crc");
    }
    if (err->bit_slip >= 0) {
        f->slip_at = (f->preamble ? SYN_PRE_BITS : 0) + err->bit_slip;
        if (f->slip_at > f->nbits)
            f->slip_at = f->nbits;
        snprintf(buf, sizeof buf, "bit_slip:%d", err->bit_slip);
        push_err(f, buf);
    }
}

static void load_bits(syn_frame_t *f)
{
    int i;
    int n = 0;
    static const uint8_t pre[2] = {0x68, 0x0C};

    if (f->preamble) {
        for (i = 0; i < SYN_PRE_BITS; i++) {
            int byte = pre[i >> 3];
            int bit = (byte >> (7 - (i & 7))) & 1;
            f->bit[n++] = (int8_t)bit;
        }
    }
    for (i = 0; i < SYN_FRAME_BITS; i++)
        f->bit[n++] = (int8_t)frame_bit_from_bytes(f->bytes, i);
    f->nbits = n;
}

static double bit_start(const syn_frame_t *f, int i)
{
    double origin = f->t0 - (f->preamble ? SYN_PRE_BITS * SYN_BIT_S : 0.0);
    double slip = 0.0;

    if (f->slip_at >= 0 && i >= f->slip_at)
        slip = 0.5 * SYN_BIT_S;
    return origin + (double)i * SYN_BIT_S + slip;
}

static double bit_phase(const syn_frame_t *f, int i)
{
    if (f->bit[i])
        return 0.0;
    return f->depth_rad;
}

static void place_window(syn_frame_t *f)
{
    f->mod_start = bit_start(f, 0);
    f->mod_end = bit_start(f, f->nbits) + f->ramp_s;
}

static double phase_at(const syn_frame_t *f, double t)
{
    double t_first = bit_start(f, 0);
    double t_after = bit_start(f, f->nbits);
    double prev, tgt, dt, u;
    int lo, hi;

    if (t < t_first || t >= t_after + f->ramp_s)
        return 0.0;
    if (t >= t_after) {
        prev = bit_phase(f, f->nbits - 1);
        if (f->ramp_s <= 0.0)
            return 0.0;
        u = (t - t_after) / f->ramp_s;
        if (u < 0.0)
            u = 0.0;
        if (u > 1.0)
            u = 1.0;
        return prev + (0.0 - prev) * u;
    }

    lo = 0;
    hi = f->nbits - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (bit_start(f, mid) <= t)
            lo = mid;
        else
            hi = mid - 1;
    }

    tgt = bit_phase(f, lo);
    prev = (lo == 0) ? 0.0 : bit_phase(f, lo - 1);
    dt = t - bit_start(f, lo);
    if (prev != tgt && f->ramp_s > 0.0 && dt < f->ramp_s) {
        u = dt / f->ramp_s;
        return prev + (tgt - prev) * u;
    }
    return tgt;
}

static int build_one(syn_frame_t *f, const eczas_synth_config_t *cfg,
                      int64_t t0_unix, int decoy, const eczas_synth_err_t *err,
                      const eczas_synth_slot_t *slot)
{
    eczas_time_fields_t fields;
    double sign;

    memset(f, 0, sizeof *f);
    f->slip_at = -1;
    f->unix_sec = t0_unix;
    f->t0 = (double)(t0_unix - cfg->start_unix);
    f->preamble = cfg->preamble_680c ? 1 : 0;
    f->decoy = decoy ? 1 : 0;
    f->ramp_s = cfg->ramp_ms * 1e-3;
    if (f->ramp_s < 0.0)
        f->ramp_s = 0.0;
    sign = cfg->invert_phase ? 1.0 : -1.0;
    f->depth_rad = sign * cfg->depth_deg * (M_PI / 180.0);

    memset(&fields, 0, sizeof fields);
    if (slot && slot->override_fields) {
        fields.n3 = slot->n3;
        fields.tz = slot->tz;
        fields.ls = slot->ls;
        fields.lss = slot->lss;
        fields.tzc = slot->tzc;
        fields.sk = slot->sk;
    } else {
        int64_t n3 = (t0_unix - SYN_EPOCH) / 3;
        if (n3 < 0 || n3 > 0x3FFFFFFFLL)
            return -1;
        fields.n3 = (uint32_t)n3;
        fields.tz = cfg->tz & 3u;
        if (cfg->leap && !decoy) {
            fields.ls = 1;
            fields.lss = 0;
            f->leap = 1;
        }
    }

    eczas_frame_encode(&fields, f->bytes);
    if (decoy)
        f->bytes[2] = 0x1F;

    /* Bits are loaded after byte corruption so the waveform matches truth. */
    apply_err(f, err);
    load_bits(f);
    if (err && err->bit_slip >= 0) {
        /* slip_at was set before load_bits rebuilt nbits; recompute. */
        f->slip_at = (f->preamble ? SYN_PRE_BITS : 0) + err->bit_slip;
        if (f->slip_at < 0)
            f->slip_at = 0;
        if (f->slip_at > f->nbits)
            f->slip_at = f->nbits;
    }
    place_window(f);
    return 0;
}

static int slot_ok(const syn_frame_t *f, double duration, double last_end)
{
    if (f->mod_start < -1e-9)
        return 0;
    if (f->mod_end > duration + 1e-9)
        return 0;
    if (f->mod_start < last_end + 1.0 - 1e-9)
        return 0;
    return 1;
}

static int64_t first_slot_unix(int64_t start)
{
    int64_t rem = start % 3;

    if (rem < 0)
        rem += 3;
    if (rem == 0)
        return start;
    return start + (3 - rem);
}

static int grow_frames(syn_frame_t **arr, size_t *cap, size_t need)
{
    syn_frame_t *p;
    size_t ncap;

    if (need <= *cap)
        return 0;
    ncap = *cap ? *cap * 2 : 8;
    while (ncap < need)
        ncap *= 2;
    p = (syn_frame_t *)realloc(*arr, ncap * sizeof(syn_frame_t));
    if (!p)
        return -1;
    *arr = p;
    *cap = ncap;
    return 0;
}

static const eczas_synth_err_t *err_for_index(const eczas_synth_config_t *cfg, int index)
{
    if (!cfg->err_by_index || index < 0 || index >= cfg->n_err)
        return NULL;
    return &cfg->err_by_index[index];
}

static int push_frame(syn_frame_t **arr, size_t *n, size_t *cap, const syn_frame_t *f)
{
    if (grow_frames(arr, cap, *n + 1) != 0)
        return -1;
    (*arr)[*n] = *f;
    (*n)++;
    return 0;
}

static int schedule_explicit(const eczas_synth_config_t *cfg,
                             syn_frame_t **arr, size_t *n, size_t *cap)
{
    int i;

    if (!cfg->explicit_slots || cfg->n_explicit <= 0)
        return 0;
    for (i = 0; i < cfg->n_explicit; i++) {
        const eczas_synth_slot_t *s = &cfg->explicit_slots[i];
        syn_frame_t fr;

        if (s->t0_unix % 3 != 0)
            return -1;
        if (build_one(&fr, cfg, s->t0_unix, s->decoy, &s->err, s) != 0)
            return -1;
        if (fr.mod_start < -1e-6 || fr.mod_end > cfg->duration_s + 1e-6)
            return -1;
        if (push_frame(arr, n, cap, &fr) != 0)
            return -1;
    }
    return 0;
}

static int schedule_auto(const eczas_synth_config_t *cfg,
                         syn_frame_t **arr, size_t *n, size_t *cap)
{
    int64_t u;
    double last_end = 0.0;
    int index = 0;
    int64_t minute = -1;
    int time_in_minute = 0;
    eczas_prng_t rng;
    size_t minute_begin = 0;

    eczas_prng_seed(&rng, eczas_prng_stream(cfg->seed, 4));

    for (u = first_slot_unix(cfg->start_unix); ; u += 3) {
        syn_frame_t fr;
        double trel = (double)(u - cfg->start_unix);
        int64_t this_minute;
        int decoy = 0;
        int sec;

        if (trel >= cfg->duration_s)
            break;

        this_minute = u / 60;
        if (this_minute != minute) {
            if (minute >= 0 && !time_in_minute && *n > minute_begin
                && cfg->slots != ECZAS_SLOT_FIRST) {
                /* Promote the first frame of the minute to a time frame.
                 * Re-encode it. Only safe when no per-index errors were
                 * applied to a decoy we are about to replace. */
                syn_frame_t repl;
                size_t k = minute_begin;
                int64_t tu = (*arr)[k].unix_sec;

                if (build_one(&repl, cfg, tu, 0, err_for_index(cfg, (int)k), NULL) == 0) {
                    repl.mod_start = (*arr)[k].mod_start;
                    /* rebuild window from the new bits */
                    place_window(&repl);
                    (*arr)[k] = repl;
                }
            }
            minute = this_minute;
            time_in_minute = 0;
            minute_begin = *n;
        }

        if (cfg->slots == ECZAS_SLOT_FIRST && index > 0)
            break;

        sec = (int)(u % 60);
        if (sec < 0)
            sec += 60;

        if (cfg->slots == ECZAS_SLOT_ALL_TIME || cfg->slots == ECZAS_SLOT_FIRST) {
            decoy = 0;
        } else if (cfg->slots == ECZAS_SLOT_TIME_AND_DECOY) {
            decoy = !(sec == 0 || sec == 30);
        } else if (cfg->slots == ECZAS_SLOT_RANDOM) {
            uint64_t r = eczas_prng_u64(&rng);
            decoy = (r % 5u) != 0u; /* about one time frame in five */
        } else {
            break;
        }

        if (build_one(&fr, cfg, u, decoy, err_for_index(cfg, index), NULL) != 0)
            return -1;
        if (!slot_ok(&fr, cfg->duration_s, last_end))
            continue;

        if (push_frame(arr, n, cap, &fr) != 0)
            return -1;
        last_end = fr.mod_end;
        if (!decoy)
            time_in_minute = 1;
        index++;
        if (cfg->slots == ECZAS_SLOT_FIRST)
            break;
    }

    if (minute >= 0 && !time_in_minute && *n > minute_begin
        && cfg->slots != ECZAS_SLOT_FIRST) {
        syn_frame_t repl;
        size_t k = minute_begin;
        int64_t tu = (*arr)[k].unix_sec;

        if (build_one(&repl, cfg, tu, 0, err_for_index(cfg, (int)k), NULL) == 0) {
            place_window(&repl);
            (*arr)[k] = repl;
        }
    }
    return 0;
}

static void sort_frames(syn_frame_t *f, size_t n)
{
    size_t i, j;

    for (i = 1; i < n; i++) {
        syn_frame_t key = f[i];
        j = i;
        while (j > 0 && f[j - 1].mod_start > key.mod_start) {
            f[j] = f[j - 1];
            j--;
        }
        f[j] = key;
    }
}

static void biquad_lowpass(biquad_t *q, double fs, double fc)
{
    double w = tan(M_PI * fc / fs);
    double w2 = w * w;
    double s = 1.4142135623730951 * w;
    double a0 = 1.0 + s + w2;

    memset(q, 0, sizeof *q);
    q->b0 = (float)(w2 / a0);
    q->b1 = (float)(2.0 * w2 / a0);
    q->b2 = q->b0;
    q->a1 = (float)(2.0 * (w2 - 1.0) / a0);
    q->a2 = (float)((1.0 - s + w2) / a0);
}

static void biquad_highpass(biquad_t *q, double fs, double fc)
{
    double w = tan(M_PI * fc / fs);
    double w2 = w * w;
    double s = 1.4142135623730951 * w;
    double a0 = 1.0 + s + w2;

    memset(q, 0, sizeof *q);
    q->b0 = (float)(1.0 / a0);
    q->b1 = (float)(-2.0 / a0);
    q->b2 = q->b0;
    q->a1 = (float)(2.0 * (w2 - 1.0) / a0);
    q->a2 = (float)((1.0 - s + w2) / a0);
}

static float biquad_run(biquad_t *q, float x)
{
    float y = q->b0 * x + q->b1 * q->x1 + q->b2 * q->x2
        - q->a1 * q->y1 - q->a2 * q->y2;

    q->x2 = q->x1;
    q->x1 = x;
    q->y2 = q->y1;
    q->y1 = y;
    return y;
}

static int in_gap(const eczas_synth_config_t *cfg, double t_tx)
{
    int i;

    for (i = 0; i < cfg->n_gaps && i < ECZAS_SYNTH_MAX_GAPS; i++) {
        if (t_tx >= cfg->gap_s0[i] && t_tx < cfg->gap_s1[i])
            return 1;
    }
    return 0;
}

static double dcc_gain(double t_tx, double dcc_db)
{
    double w;

    if (dcc_db <= 0.0 || t_tx < 0.0)
        return 1.0;
    /* Period 0.5 s, attenuation from 0 down to -dcc_db. */
    w = 0.5 - 0.5 * cos(2.0 * M_PI * t_tx / 0.5);
    return pow(10.0, (-dcc_db * w) / 20.0);
}

static double choose_amplitude(const eczas_synth_config_t *cfg)
{
    double A = 8000.0;
    double crest = 1.0;

    if (cfg->am_rms > 0.0)
        crest += 5.0 * cfg->am_rms;
    if (cfg->awgn && cfg->cnr_db > -80.0) {
        double cnr = pow(10.0, cfg->cnr_db / 10.0);
        double sigma_over_A;

        if (cnr < 1e-6)
            cnr = 1e-6;
        sigma_over_A = sqrt(cfg->fs / (400.0 * cnr));
        crest += 5.0 * sigma_over_A;
    }
    if (cfg->image_on && cfg->rx == ECZAS_RX_DSB) {
        double ar = pow(10.0, cfg->image_dbc / 20.0);
        if (ar < 0.0)
            ar = 0.0;
        crest += 4.0 * ar;
    }
    if (A * crest > 28000.0)
        A = 28000.0 / crest;
    if (A < 100.0)
        A = 100.0;
    return A;
}

static int fill_coloured(float *dst, size_t n, double fs, uint64_t seed,
                         int highpass, double hp_fc, double lp_fc, float target_std)
{
    biquad_t hp, lp;
    eczas_prng_t rng;
    size_t i;
    double acc = 0.0;
    double scale;
    int use_hp = highpass && hp_fc > 1.0 && hp_fc < 0.45 * fs;
    int use_lp = lp_fc > 1.0 && lp_fc < 0.49 * fs;

    if (!dst || n == 0)
        return 0;
    eczas_prng_seed(&rng, seed);
    if (use_hp)
        biquad_highpass(&hp, fs, hp_fc);
    if (use_lp)
        biquad_lowpass(&lp, fs, lp_fc);

    for (i = 0; i < n; i++) {
        float x = eczas_prng_normal(&rng);
        if (use_hp)
            x = biquad_run(&hp, x);
        if (use_lp)
            x = biquad_run(&lp, x);
        dst[i] = x;
    }

    /* Skip the filter transient when measuring level. */
    {
        size_t i0 = n / 10;
        size_t count = 0;
        if (i0 > n)
            i0 = 0;
        for (i = i0; i < n; i++) {
            double v = dst[i];
            acc += v * v;
            count++;
        }
        if (count == 0 || acc <= 0.0)
            return -1;
        scale = (double)target_std / sqrt(acc / (double)count);
    }
    for (i = 0; i < n; i++)
        dst[i] = (float)(dst[i] * scale);
    return 0;
}

static int fill_truth(const eczas_synth_config_t *cfg, const syn_frame_t *frames,
                      size_t nf, double fs_eff, double delay_s, eczas_truth_t *truth)
{
    size_t i;
    int64_t sec;
    double dur = cfg->duration_s;
    size_t nsec = 0;

    truth->meta.fs = cfg->fs;
    truth->meta.f_if = cfg->f_if;
    truth->meta.start_unix = cfg->start_unix;
    truth->meta.duration_s = cfg->duration_s;
    truth->meta.seed = cfg->seed;
    truth->meta.clock_ppm = cfg->clock_ppm;
    truth->meta.delay_us = cfg->delay_us;
    truth->meta.depth_deg = cfg->depth_deg;
    truth->meta.ramp_ms = cfg->ramp_ms;
    truth->meta.invert_phase = cfg->invert_phase ? 1 : 0;
    truth->meta.rx_ssb = cfg->rx == ECZAS_RX_SSB ? 1 : 0;

    for (sec = 0; (double)sec < dur - 1e-12; sec++)
        nsec++;
    truth->seconds = (eczas_truth_second_t *)calloc(nsec ? nsec : 1, sizeof(eczas_truth_second_t));
    if (!truth->seconds)
        return -1;
    truth->n_seconds = nsec;
    for (i = 0; i < nsec; i++) {
        double sample = ((double)i + delay_s) * fs_eff;
        truth->seconds[i].unix_sec = cfg->start_unix + (int64_t)i;
        truth->seconds[i].sample_q16 = q16_from_sample(sample);
    }

    truth->frames = (eczas_truth_frame_t *)calloc(nf ? nf : 1, sizeof(eczas_truth_frame_t));
    if (!truth->frames)
        return -1;
    truth->n_frames = nf;
    for (i = 0; i < nf; i++) {
        eczas_truth_frame_t *d = &truth->frames[i];
        double sample = (frames[i].t0 + delay_s) * fs_eff;
        int e;

        d->t0_q16 = q16_from_sample(sample);
        d->unix_sec = frames[i].unix_sec;
        memcpy(d->bytes, frames[i].bytes, 12);
        d->type = frames[i].decoy ? ECZAS_TRUTH_DECOY : ECZAS_TRUTH_TIME;
        d->preamble_680c = frames[i].preamble;
        d->leap = frames[i].leap;
        d->n_err = frames[i].n_err;
        for (e = 0; e < d->n_err; e++)
            memcpy(d->err[e], frames[i].err[e], sizeof d->err[e]);
    }

    if (cfg->n_gaps > 0) {
        int ng = cfg->n_gaps;
        if (ng > ECZAS_SYNTH_MAX_GAPS)
            ng = ECZAS_SYNTH_MAX_GAPS;
        truth->gaps = (eczas_truth_gap_t *)calloc((size_t)ng, sizeof(eczas_truth_gap_t));
        if (!truth->gaps)
            return -1;
        truth->n_gaps = (size_t)ng;
        for (i = 0; i < (size_t)ng; i++) {
            truth->gaps[i].start_s = cfg->gap_s0[i];
            truth->gaps[i].end_s = cfg->gap_s1[i];
            truth->gaps[i].start_q16 = q16_from_sample((cfg->gap_s0[i] + delay_s) * fs_eff);
            truth->gaps[i].end_q16 = q16_from_sample((cfg->gap_s1[i] + delay_s) * fs_eff);
        }
    }
    return 0;
}

int eczas_synth_render(const eczas_synth_config_t *cfg,
                       int16_t **pcm, size_t *n_out,
                       eczas_truth_t *truth)
{
    syn_frame_t *frames = NULL;
    size_t nf = 0, cap = 0;
    size_t n = 0;
    size_t i;
    int16_t *buf = NULL;
    float *am = NULL;
    float *ii = NULL;
    float *iq = NULL;
    double fs_eff, delay_s, A, sigma;
    int use_image;
    int fi = 0;
    int rc = -1;
    eczas_prng_t noise_rng;

    if (!cfg || !pcm || !n_out || !truth)
        return -1;
    *pcm = NULL;
    *n_out = 0;
    eczas_truth_free(truth);
    eczas_truth_init(truth);

    if (!(cfg->fs > 0.0) || !(cfg->duration_s > 0.0) || !(cfg->f_if > 0.0))
        return -1;
    if (cfg->duration_s > 1.0e7 || cfg->fs > 1.0e7)
        return -1;

    n = (size_t)llround(cfg->duration_s * cfg->fs);
    if (n == 0)
        return -1;

    if (cfg->slots == ECZAS_SLOT_EXPLICIT) {
        if (schedule_explicit(cfg, &frames, &nf, &cap) != 0)
            goto done;
    } else if (cfg->slots != ECZAS_SLOT_NONE) {
        if (schedule_auto(cfg, &frames, &nf, &cap) != 0)
            goto done;
    }
    sort_frames(frames, nf);

    fs_eff = cfg->fs * (1.0 + cfg->clock_ppm * 1e-6);
    if (!(fs_eff > 0.0))
        goto done;
    delay_s = cfg->delay_us * 1e-6;
    A = choose_amplitude(cfg);
    sigma = 0.0;
    if (cfg->awgn) {
        double cnr = pow(10.0, cfg->cnr_db / 10.0);
        if (cnr < 1e-8)
            cnr = 1e-8;
        sigma = A * sqrt(cfg->fs / (400.0 * cnr));
    }

    use_image = cfg->image_on && cfg->rx == ECZAS_RX_DSB;
    buf = (int16_t *)malloc(n * sizeof(int16_t));
    if (!buf)
        goto done;

    if (cfg->am_rms > 0.0) {
        double lp = 4500.0;
        if (lp > 0.45 * cfg->fs)
            lp = 0.45 * cfg->fs;
        am = (float *)malloc(n * sizeof(float));
        if (!am)
            goto done;
        if (fill_coloured(am, n, cfg->fs, eczas_prng_stream(cfg->seed, 1),
                1, 100.0, lp, (float)cfg->am_rms) != 0)
            goto done;
        for (i = 0; i < n; i++) {
            if (am[i] < -0.95f)
                am[i] = -0.95f;
        }
    }

    if (use_image) {
        double v = (A * A * 0.5) * pow(10.0, cfg->image_dbc / 10.0);
        float std = (float)sqrt(v > 0.0 ? v : 0.0);
        double lp = 500.0;
        if (lp > 0.45 * cfg->fs)
            lp = 0.45 * cfg->fs;
        ii = (float *)malloc(n * sizeof(float));
        iq = (float *)malloc(n * sizeof(float));
        if (!ii || !iq)
            goto done;
        if (fill_coloured(ii, n, cfg->fs, eczas_prng_stream(cfg->seed, 2),
                0, 0.0, lp, std) != 0)
            goto done;
        if (fill_coloured(iq, n, cfg->fs, eczas_prng_stream(cfg->seed, 3),
                0, 0.0, lp, std) != 0)
            goto done;
    }

    eczas_prng_seed(&noise_rng, eczas_prng_stream(cfg->seed, 5));

    for (i = 0; i < n; i++) {
        double t_real = (double)i / fs_eff;
        double t_tx = t_real - delay_s;
        double phi = 0.0;
        double th, tw;
        double env;
        float c0, s0, cp, sp;
        float sample;
        float m = 0.0f;

        if (t_tx >= 0.0 && nf) {
            while (fi < (int)nf && t_tx >= frames[fi].mod_end)
                fi++;
            if (fi < (int)nf && t_tx >= frames[fi].mod_start)
                phi = phase_at(&frames[fi], t_tx);
        }

        th = 2.0 * M_PI * ((cfg->f_if + cfg->freq_offset_hz) * t_real
            + 0.5 * cfg->freq_drift_hz_s * t_real * t_real);
        tw = th / (2.0 * M_PI);
        th = (tw - floor(tw)) * (2.0 * M_PI);
        c0 = cosf((float)th);
        s0 = sinf((float)th);

        cp = cosf((float)phi);
        sp = sinf((float)phi);

        env = A * dcc_gain(t_tx, cfg->dcc_db);
        if (am && t_tx >= 0.0)
            m = am[i];
        env *= (double)(1.0f + m);
        if (t_tx >= 0.0 && in_gap(cfg, t_tx))
            env = 0.0;

        sample = (float)env * (c0 * cp - s0 * sp);
        if (ii) {
            sample += ii[i] * c0;
            sample -= iq[i] * s0;
        }
        if (cfg->awgn)
            sample += (float)sigma * eczas_prng_normal(&noise_rng);

        if (sample > 32767.0f)
            sample = 32767.0f;
        if (sample < -32768.0f)
            sample = -32768.0f;
        buf[i] = (int16_t)lrintf(sample);
    }

    if (fill_truth(cfg, frames, nf, fs_eff, delay_s, truth) != 0)
        goto done;

    *pcm = buf;
    *n_out = n;
    buf = NULL;
    rc = 0;

done:
    free(buf);
    free(am);
    free(ii);
    free(iq);
    free(frames);
    if (rc != 0) {
        eczas_truth_free(truth);
        eczas_truth_init(truth);
        *pcm = NULL;
        *n_out = 0;
    }
    return rc;
}
