#include "am_radio_dsp.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 1st-order audio HPF (~150 Hz at fs = 8000 Hz):
 *   k = tan(pi * 150 / 8000) = 0.0589738
 *   p = (1 - k) / (1 + k) = 0.8886205
 *   g = (1 + p) / 2       = 0.9443103
 */
#define AUDIO_HPF_G      0.9443103f
#define AUDIO_HPF_P      0.8886205f
#define AUDIO_AGC_TARGET 16000.0f
#define AUDIO_AGC_FLOOR  4.0f
#define AUDIO_DC_ALPHA   0.001f

static void biquad_butter2_lpf(am_biquad_t *bq, double fc_hz, double fs_hz)
{
    double k = tan(M_PI * fc_hz / fs_hz);
    double k2 = k * k;
    double norm = 1.0 / (1.0 + 1.4142135623730951 * k + k2);

    bq->b0 = (float)(k2 * norm);
    bq->b1 = (float)(2.0 * k2 * norm);
    bq->b2 = bq->b0;
    bq->a1 = (float)(2.0 * (k2 - 1.0) * norm);
    bq->a2 = (float)((1.0 - 1.4142135623730951 * k + k2) * norm);
    bq->z1 = 0.0f;
    bq->z2 = 0.0f;
}

static inline float biquad_step(am_biquad_t *bq, float x)
{
    float y = bq->b0 * x + bq->z1;

    bq->z1 = bq->b1 * x - bq->a1 * y + bq->z2;
    bq->z2 = bq->b2 * x - bq->a2 * y;
    return y;
}

static inline float lut_sin(const am_radio_dsp_t *st, uint32_t ph)
{
    uint32_t idx = ph >> 24;
    float frac = (float)((ph >> 8) & 0xFFFFu) * (1.0f / 65536.0f);
    float a = st->sin_tab[idx];
    float b = st->sin_tab[idx + 1u];

    return a + (b - a) * frac;
}

static inline float lut_cos(const am_radio_dsp_t *st, uint32_t ph)
{
    return lut_sin(st, ph + 0x40000000u);
}

static uint32_t freq_to_step(double freq_hz, double fs_hz)
{
    double scaled = (freq_hz / fs_hz) * 4294967296.0;

    if (scaled < 0.0)
        return 0u;
    return (uint32_t)(scaled + 0.5);
}

static int16_t clamp_adc12(float v)
{
    if (v <= 0.0f)
        return 0;
    if (v >= 4095.0f)
        return 4095;
    return (int16_t)(v + 0.5f);
}

static int16_t clamp_pcm16(float v)
{
    if (v >= 32767.0f)
        return 32767;
    if (v <= -32768.0f)
        return -32768;
    return (int16_t)lrintf(v);
}

void am_radio_dsp_reset(am_radio_dsp_t *st)
{
    if (!st)
        return;
    st->dc_est = AM_RADIO_ADC_MIDPOINT;
    st->ddc_phase = 0u;
    st->am_phase = 0u;
    st->clk_lpf.z1 = 0.0f;
    st->clk_lpf.z2 = 0.0f;
    st->am_lpf_i.z1 = 0.0f;
    st->am_lpf_i.z2 = 0.0f;
    st->am_lpf_q.z1 = 0.0f;
    st->am_lpf_q.z2 = 0.0f;
    st->decim_cnt = 0u;
    st->carrier_avg = 0.0f;
    st->hpf_x1 = 0.0f;
    st->hpf_y1 = 0.0f;
    st->nb_env = 0.0f;
    st->nb_last_clean = 0.0f;
    st->nb_smooth = 0.0f;
}

void am_radio_dsp_init(am_radio_dsp_t *st, eczas_rx_mode_t mode)
{
    uint32_t i;

    if (!st)
        return;
    memset(st, 0, sizeof *st);
    st->mode = mode;
    st->dnr_enabled = 0;
    st->ddc_step = freq_to_step(AM_RADIO_DDC_MIX_HZ, AM_RADIO_FS_IN_HZ);
    st->am_step = freq_to_step(AM_RADIO_IF_WIDE_HZ, AM_RADIO_FS_IN_HZ);
    biquad_butter2_lpf(&st->clk_lpf, 2000.0, AM_RADIO_FS_IN_HZ);
    biquad_butter2_lpf(&st->am_lpf_i, 3600.0, AM_RADIO_FS_IN_HZ);
    biquad_butter2_lpf(&st->am_lpf_q, 3600.0, AM_RADIO_FS_IN_HZ);
    for (i = 0u; i <= AM_RADIO_SIN_LUT_SIZE; i++) {
        double angle = (2.0 * M_PI * (double)i) / (double)AM_RADIO_SIN_LUT_SIZE;
        st->sin_tab[i] = (float)sin(angle);
    }
    am_radio_dsp_reset(st);
}

void am_radio_dsp_set_mode(am_radio_dsp_t *st, eczas_rx_mode_t mode)
{
    if (!st)
        return;
    if (st->mode != mode) {
        st->mode = mode;
        am_radio_dsp_reset(st);
    }
}

void am_radio_dsp_set_dnr(am_radio_dsp_t *st, int enabled)
{
    if (!st)
        return;
    st->dnr_enabled = enabled ? 1 : 0;
}

static float apply_audio_dnr(am_radio_dsp_t *st, float ac)
{
    float mag = fabsf(ac);
    float limit;
    float clean = ac;

    if (st->nb_env <= 0.0f) {
        st->nb_env = mag + 0.5f;
    } else {
        float thresh = st->nb_env * 3.5f;

        if (thresh < 2.0f)
            thresh = 2.0f;
        if (mag > thresh) {
            /* Impulse spike detected: clamp toward last clean audio sample. */
            limit = st->nb_env * 1.5f;
            if (ac > limit)
                clean = 0.5f * st->nb_last_clean + 0.5f * limit;
            else if (ac < -limit)
                clean = 0.5f * st->nb_last_clean - 0.5f * limit;
            st->nb_env += 0.002f * (thresh - st->nb_env);
        } else {
            st->nb_env += 0.02f * (mag - st->nb_env);
            st->nb_last_clean = clean;
        }
    }

    /* Gentle 1-pole speech-preserving smoothing filter (~1.8 kHz @ 8 kHz). */
    st->nb_smooth += 0.55f * (clean - st->nb_smooth);
    return st->nb_smooth;
}

void am_radio_dsp_process_sample(am_radio_dsp_t *st,
                                 int16_t adc_sample,
                                 int16_t *time_sample_out,
                                 int16_t *audio_pcm_out,
                                 int *audio_ready)
{
    float x;
    float ddc_cos;
    float clk_mixed;
    float clk_filt;
    float am_cos;
    float am_sin;
    float i_filt;
    float q_filt;

    if (!st) {
        if (time_sample_out)
            *time_sample_out = adc_sample;
        if (audio_pcm_out)
            *audio_pcm_out = 0;
        if (audio_ready)
            *audio_ready = 0;
        return;
    }

    if (st->mode == ECZAS_RX_MODE_NARROWBAND) {
        if (time_sample_out)
            *time_sample_out = adc_sample;
        if (audio_pcm_out)
            *audio_pcm_out = 0;
        if (audio_ready)
            *audio_ready = 0;
        return;
    }

    /* 1. DC removal (slow midpoint tracking). */
    x = (float)adc_sample - st->dc_est;
    st->dc_est += AUDIO_DC_ALPHA * x;

    /* 2. Clock channel: real DDC 9946.24 Hz -> 988.70 Hz + 2 kHz Butterworth LPF. */
    ddc_cos = lut_cos(st, st->ddc_phase);
    st->ddc_phase += st->ddc_step;
    clk_mixed = 2.0f * x * ddc_cos;
    clk_filt = biquad_step(&st->clk_lpf, clk_mixed);
    if (time_sample_out)
        *time_sample_out = clamp_adc12(clk_filt + AM_RADIO_ADC_MIDPOINT);

    /* 3. Polskie Radio Jedynka AM channel: quadrature mix at 9946.24 Hz + 3.6 kHz I/Q LPF. */
    am_cos = lut_cos(st, st->am_phase);
    am_sin = lut_sin(st, st->am_phase);
    st->am_phase += st->am_step;
    i_filt = biquad_step(&st->am_lpf_i, x * am_cos);
    q_filt = biquad_step(&st->am_lpf_q, -x * am_sin);

    /* 4. 5:1 decimation (40 kS/s -> 8 kS/s) + synchronous envelope + HPF + DNR + AGC. */
    st->decim_cnt++;
    if (st->decim_cnt < AM_RADIO_DECIM_FACTOR) {
        if (audio_ready)
            *audio_ready = 0;
        return;
    }
    st->decim_cnt = 0u;

    {
        float env = sqrtf(i_filt * i_filt + q_filt * q_filt);
        float ac;
        float gain;
        float out_f;

        if (st->carrier_avg <= 0.0f)
            st->carrier_avg = env;
        else
            st->carrier_avg += 0.002f * (env - st->carrier_avg);

        /* 150 Hz HPF DC blocker removes carrier DC component. */
        ac = AUDIO_HPF_G * (env - st->hpf_x1) + AUDIO_HPF_P * st->hpf_y1;
        st->hpf_x1 = env;
        st->hpf_y1 = ac;

        if (st->dnr_enabled)
            ac = apply_audio_dnr(st, ac);

        /* Carrier-referenced AGC: keeps modulation depth consistent without
         * boosting pure-PM silence when no AM modulation is present. */
        gain = AUDIO_AGC_TARGET / (st->carrier_avg + AUDIO_AGC_FLOOR);
        out_f = ac * gain;

        if (audio_pcm_out)
            *audio_pcm_out = clamp_pcm16(out_f);
        if (audio_ready)
            *audio_ready = 1;
    }
}

uint8_t am_ulaw_encode(int16_t sample)
{
    static const uint8_t exp_lut[256] = {
        0,0,1,1,2,2,2,2,3,3,3,3,3,3,3,3,
        4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,4,
        5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,
        5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,
        6,6,6,6,6,6,6,6,6,6,6,6,6,6,6,6,
        6,6,6,6,6,6,6,6,6,6,6,6,6,6,6,6,
        6,6,6,6,6,6,6,6,6,6,6,6,6,6,6,6,
        6,6,6,6,6,6,6,6,6,6,6,6,6,6,6,6,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,
        7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7
    };
    uint32_t sign = 0u;
    int32_t mag = (int32_t)sample;
    uint32_t exponent;
    uint32_t mantissa;
    uint8_t ulaw;

    if (mag < 0) {
        sign = 0x80u;
        mag = -mag;
    }
    if (mag > 32635)
        mag = 32635;
    mag += 0x84;
    exponent = exp_lut[((uint32_t)mag >> 7) & 0xFFu];
    mantissa = ((uint32_t)mag >> (exponent + 3u)) & 0x0Fu;
    ulaw = (uint8_t)(~(sign | (exponent << 4) | mantissa));
    return ulaw;
}

int16_t am_ulaw_decode(uint8_t ulaw)
{
    uint32_t u = (uint32_t)(~ulaw) & 0xFFu;
    uint32_t sign = u & 0x80u;
    uint32_t exponent = (u >> 4) & 0x07u;
    uint32_t mantissa = u & 0x0Fu;
    int32_t sample = (int32_t)((((mantissa << 3) + 0x84u) << exponent) - 0x84u);

    if (sign != 0u)
        sample = -sample;
    return (int16_t)sample;
}

size_t am_base64_encode(const uint8_t *in, size_t in_len,
                        char *out, size_t out_cap)
{
    static const char b64[65] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t out_len = ((in_len + 2u) / 3u) * 4u;
    size_t i = 0u;
    size_t o = 0u;

    if (!out || out_cap <= out_len)
        return 0u;
    if (in_len > 0u && !in)
        return 0u;

    while (i + 3u <= in_len) {
        uint32_t v = ((uint32_t)in[i] << 16) |
                     ((uint32_t)in[i + 1u] << 8) |
                     (uint32_t)in[i + 2u];
        out[o++] = b64[(v >> 18) & 0x3Fu];
        out[o++] = b64[(v >> 12) & 0x3Fu];
        out[o++] = b64[(v >> 6) & 0x3Fu];
        out[o++] = b64[v & 0x3Fu];
        i += 3u;
    }
    if (i < in_len) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1u < in_len)
            v |= (uint32_t)in[i + 1u] << 8;
        out[o++] = b64[(v >> 18) & 0x3Fu];
        out[o++] = b64[(v >> 12) & 0x3Fu];
        out[o++] = (i + 1u < in_len) ? b64[(v >> 6) & 0x3Fu] : '=';
        out[o++] = '=';
    }
    out[o] = '\0';
    return o;
}

static int cmd_eq(const char *norm, const char *target)
{
    return strcmp(norm, target) == 0;
}

am_radio_cmd_kind_t am_radio_parse_cmd(const char *line)
{
    char norm[48];
    size_t len = 0u;
    int in_space = 1;
    const char *p = line;

    if (!p)
        return AM_CMD_NONE;
    while (*p != '\0' && len + 1u < sizeof norm) {
        unsigned char c = (unsigned char)*p++;
        if (c == '\r' || c == '\n')
            break;
        if (isspace(c)) {
            if (!in_space && len + 1u < sizeof norm) {
                norm[len++] = ' ';
                in_space = 1;
            }
        } else {
            norm[len++] = (char)toupper(c);
            in_space = 0;
        }
    }
    while (len > 0u && norm[len - 1u] == ' ')
        len--;
    norm[len] = '\0';

    if (cmd_eq(norm, "MODE TIME"))
        return AM_CMD_MODE_TIME;
    if (cmd_eq(norm, "MODE RADIO"))
        return AM_CMD_MODE_RADIO;
    if (cmd_eq(norm, "AUDIO PIN ON"))
        return AM_CMD_AUDIO_PIN_ON;
    if (cmd_eq(norm, "AUDIO PIN OFF"))
        return AM_CMD_AUDIO_PIN_OFF;
    if (cmd_eq(norm, "AUDIO USB ON"))
        return AM_CMD_AUDIO_USB_ON;
    if (cmd_eq(norm, "AUDIO USB OFF"))
        return AM_CMD_AUDIO_USB_OFF;
    if (cmd_eq(norm, "DNR ON"))
        return AM_CMD_DNR_ON;
    if (cmd_eq(norm, "DNR OFF"))
        return AM_CMD_DNR_OFF;
    if (cmd_eq(norm, "STATUS"))
        return AM_CMD_STATUS;
    return AM_CMD_NONE;
}
