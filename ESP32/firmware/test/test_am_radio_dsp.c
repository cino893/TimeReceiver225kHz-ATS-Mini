#include "am_radio_dsp.h"
#include "lo_check.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

static double wrap_pi(double a)
{
    while (a > M_PI)
        a -= 2.0 * M_PI;
    while (a < -M_PI)
        a += 2.0 * M_PI;
    return a;
}

/* 1. Narrowband passthrough + DDC frequency accuracy & +-1 rad phase step preservation. */
static int test_ddc_and_phase_step(void)
{
    am_radio_dsp_t st;
    int16_t t_out = 0;
    int16_t a_out = 0;
    int a_ready = 0;
    const double fs = AM_RADIO_FS_IN_HZ;
    const double f_if_wide = AM_RADIO_IF_WIDE_HZ;
    const double f_if_narrow = AM_RADIO_IF_NARROW_HZ;
    const int n_total = 16000; /* 400 ms at 40 kS/s */
    const int n_step = 8000;   /* 200 ms: apply +1.0 rad phase step */
    double re1 = 0.0, im1 = 0.0;
    double re2 = 0.0, im2 = 0.0;
    double re_img = 0.0, im_img = 0.0;
    double ph1, ph2, dph, mag1, mag_img;
    int k;

    /* Narrowband passthrough check */
    am_radio_dsp_init(&st, ECZAS_RX_MODE_NARROWBAND);
    am_radio_dsp_process_sample(&st, 2345, &t_out, &a_out, &a_ready);
    if (t_out != 2345 || a_ready != 0)
        return fail("narrowband mode must pass sample straight through");

    /* Wideband DDC accuracy + phase preservation */
    am_radio_dsp_init(&st, ECZAS_RX_MODE_WIDEBAND_RADIO);
    for (k = 0; k < n_total; k++) {
        double t = (double)k / fs;
        double phi = (k >= n_step) ? 1.0 : 0.0;
        double s = 2048.0 + 700.0 * cos(2.0 * M_PI * f_if_wide * t + phi);
        int16_t adc = (int16_t)llround(s);
        double x;

        am_radio_dsp_process_sample(&st, adc, &t_out, &a_out, &a_ready);
        x = (double)t_out - 2048.0;

        /* Measure coherent I/Q at target 988.70 Hz before and after step */
        if (k >= 2000 && k < n_step - 400) {
            double w = 2.0 * M_PI * f_if_narrow * t;
            double w_img = 2.0 * M_PI * (f_if_wide + AM_RADIO_DDC_MIX_HZ) * t;
            re1 += x * cos(w);
            im1 -= x * sin(w);
            re_img += x * cos(w_img);
            im_img -= x * sin(w_img);
        } else if (k >= n_step + 1000 && k < n_total) {
            double w = 2.0 * M_PI * f_if_narrow * t;
            re2 += x * cos(w);
            im2 -= x * sin(w);
        }
    }

    mag1 = hypot(re1, im1) / (double)(n_step - 2400);
    mag_img = hypot(re_img, im_img) / (double)(n_step - 2400);
    ph1 = atan2(im1, re1);
    ph2 = atan2(im2, re2);
    dph = wrap_pi(ph2 - ph1);

    if (mag1 < 250.0)
        return fail("DDC output amplitude at 988.70 Hz too low");
    if (mag_img > mag1 * 0.01)
        return fail("DDC upper mixing product (~18.9 kHz) not sufficiently rejected");
    if (fabs(dph - 1.0) > 0.05) {
        fprintf(stderr, "measured phase step = %.4f rad (expected 1.0000)\n", dph);
        return fail("DDC did not preserve +1 rad phase step");
    }
    return 0;
}

/* 2. AM 1 kHz tone at 50% modulation depth + 3. AM/PM orthogonality. */
static int test_am_demod_and_orthogonality(void)
{
    am_radio_dsp_t st_am;
    am_radio_dsp_t st_pm;
    const double fs = AM_RADIO_FS_IN_HZ;
    const double f_if_wide = AM_RADIO_IF_WIDE_HZ;
    const double f_tone = 1000.0;
    const int n_total = 40000; /* 1.0 s at 40 kS/s -> 8000 audio samples */
    double am_re = 0.0, am_im = 0.0;
    double am_sq = 0.0;
    double pm_sq = 0.0;
    int audio_idx = 0;
    int meas_cnt = 0;
    int k;

    am_radio_dsp_init(&st_am, ECZAS_RX_MODE_WIDEBAND_RADIO);
    am_radio_dsp_init(&st_pm, ECZAS_RX_MODE_WIDEBAND_RADIO);

    for (k = 0; k < n_total; k++) {
        double t = (double)k / fs;
        /* Simultaneous 50% AM 1 kHz tone + 50-baud +-1 rad PM square wave */
        int bit = ((k / 800) & 1);
        double pm_phi = bit ? 1.0 : 0.0;
        double s_am = 2048.0 + 700.0 * (1.0 + 0.5 * cos(2.0 * M_PI * f_tone * t)) *
                      cos(2.0 * M_PI * f_if_wide * t + pm_phi);
        /* Pure 50-baud +-1 rad PM carrier (0% AM) */
        double s_pm = 2048.0 + 700.0 * cos(2.0 * M_PI * f_if_wide * t + pm_phi);
        int16_t t_out = 0;
        int16_t a_am = 0;
        int16_t a_pm = 0;
        int r_am = 0;
        int r_pm = 0;

        am_radio_dsp_process_sample(&st_am, (int16_t)llround(s_am), &t_out, &a_am, &r_am);
        am_radio_dsp_process_sample(&st_pm, (int16_t)llround(s_pm), &t_out, &a_pm, &r_pm);

        if (r_am != r_pm)
            return fail("decimation cadence mismatch");
        if (r_am) {
            if (audio_idx >= 3000) {
                double ta = (double)audio_idx / (double)AM_RADIO_FS_AUDIO_HZ;
                double w = 2.0 * M_PI * f_tone * ta;
                am_re += (double)a_am * cos(w);
                am_im -= (double)a_am * sin(w);
                am_sq += (double)a_am * (double)a_am;
                pm_sq += (double)a_pm * (double)a_pm;
                meas_cnt++;
            }
            audio_idx++;
        }
    }

    if (audio_idx != 8000)
        return fail("expected exactly 8000 audio samples in 1.0 s");

    {
        double am_tone_amp = 2.0 * hypot(am_re, am_im) / (double)meas_cnt;
        double am_rms = sqrt(am_sq / (double)meas_cnt);
        double pm_rms = sqrt(pm_sq / (double)meas_cnt);
        double ratio_db = 20.0 * log10(am_rms / (pm_rms + 1e-6));

        if (am_tone_amp < 4000.0) {
            fprintf(stderr, "AM 1 kHz tone amp = %.1f (expected > 4000)\n", am_tone_amp);
            return fail("AM 1 kHz demodulated tone too weak");
        }
        if (ratio_db < 20.0) {
            fprintf(stderr, "AM/PM isolation = %.1f dB (am_rms=%.1f pm_rms=%.1f)\n",
                    ratio_db, am_rms, pm_rms);
            return fail("AM/PM orthogonality below 20 dB");
        }
    }
    return 0;
}

/* 4. Noise Blanker spike suppression, G.711 mu-law round-trip, Base64, CLI, LO divider. */
static int test_dnr_ulaw_b64_cli_and_divider(void)
{
    am_radio_dsp_t st_raw;
    am_radio_dsp_t st_dnr;
    const double fs = AM_RADIO_FS_IN_HZ;
    const double f_if_wide = AM_RADIO_IF_WIDE_HZ;
    int32_t peak_raw = 0;
    int32_t peak_dnr = 0;
    int k;

    am_radio_dsp_init(&st_raw, ECZAS_RX_MODE_WIDEBAND_RADIO);
    am_radio_dsp_init(&st_dnr, ECZAS_RX_MODE_WIDEBAND_RADIO);
    am_radio_dsp_set_dnr(&st_dnr, 1);

    for (k = 0; k < 20000; k++) {
        double t = (double)k / fs;
        double env = 1.0 + 0.15 * cos(2.0 * M_PI * 800.0 * t);
        if (k >= 12000 && k < 12008)
            env = 3.2; /* Short broadband impulse spike */
        double s = 2048.0 + 400.0 * env * cos(2.0 * M_PI * f_if_wide * t);
        int16_t adc = (int16_t)llround(s);
        int16_t t_out = 0, a_raw = 0, a_dnr = 0;
        int r1 = 0, r2 = 0;

        am_radio_dsp_process_sample(&st_raw, adc, &t_out, &a_raw, &r1);
        am_radio_dsp_process_sample(&st_dnr, adc, &t_out, &a_dnr, &r2);
        if (r1 && k >= 11980 && k <= 12100) {
            int32_t ar = abs((int)a_raw);
            int32_t ad = abs((int)a_dnr);
            if (ar > peak_raw)
                peak_raw = ar;
            if (ad > peak_dnr)
                peak_dnr = ad;
        }
    }
    if (peak_raw < 5000 || peak_dnr >= (peak_raw * 7) / 10) {
        fprintf(stderr, "DNR spike peaks: raw=%d dnr=%d\n", (int)peak_raw, (int)peak_dnr);
        return fail("DNR noise blanker did not suppress impulse spike");
    }

    /* G.711 mu-law round-trip accuracy */
    {
        static const int16_t vecs[] = {
            0, 64, -64, 500, -500, 4000, -4000, 16000, -16000, 30000, -30000
        };
        size_t i;

        for (i = 0u; i < sizeof(vecs) / sizeof(vecs[0]); i++) {
            uint8_t u = am_ulaw_encode(vecs[i]);
            int16_t dec = am_ulaw_decode(u);
            int32_t err = abs((int)dec - (int)vecs[i]);
            int32_t tol = abs((int)vecs[i]) / 16 + 32;
            if (err > tol)
                return fail("G.711 mu-law round-trip error out of tolerance");
        }
    }

    /* RFC 4648 Base64 vector check + 160-byte audio packet size check */
    {
        const uint8_t msg[6] = {'f', 'o', 'o', 'b', 'a', 'r'};
        char out[32];
        size_t n = am_base64_encode(msg, 6u, out, sizeof out);
        uint8_t pkt[AM_RADIO_PACKET_SAMPLES];
        char b64_pkt[AM_RADIO_BASE64_MAX];

        if (n != 8u || strcmp(out, "Zm9vYmFy") != 0)
            return fail("Base64 vector 'foobar' mismatch");
        memset(pkt, 0xFF, sizeof pkt);
        if (am_base64_encode(pkt, sizeof pkt, b64_pkt, sizeof b64_pkt) != 216u)
            return fail("160-byte packet must encode to 216 Base64 chars");
    }

    /* CLI command parser checks */
    if (am_radio_parse_cmd("  mode radio \r\n") != AM_CMD_MODE_RADIO ||
        am_radio_parse_cmd("MODE TIME") != AM_CMD_MODE_TIME ||
        am_radio_parse_cmd("audio pin on") != AM_CMD_AUDIO_PIN_ON ||
        am_radio_parse_cmd("AUDIO PIN OFF") != AM_CMD_AUDIO_PIN_OFF ||
        am_radio_parse_cmd("AUDIO USB ON") != AM_CMD_AUDIO_USB_ON ||
        am_radio_parse_cmd("AUDIO USB OFF") != AM_CMD_AUDIO_USB_OFF ||
        am_radio_parse_cmd("dnr on") != AM_CMD_DNR_ON ||
        am_radio_parse_cmd("dnr off") != AM_CMD_DNR_OFF ||
        am_radio_parse_cmd("status") != AM_CMD_STATUS ||
        am_radio_parse_cmd("INVALID CMD") != AM_CMD_NONE)
        return fail("ASCII CLI command parser mismatch");

    /* Narrowband & Wideband LEDC divider verification */
    if (!lo_divider_ok(0xB100u, 1u, 1u) || lo_divider_ok(0xBA00u, 1u, 1u))
        return fail("narrowband lo_divider_ok mismatch");
    if (!lo_divider_ok_wideband(0xBA00u, 1u, 1u) ||
        lo_divider_ok_wideband(0xB100u, 1u, 1u) ||
        lo_divider_ok_wideband(0xBA01u, 1u, 1u) ||
        lo_divider_ok_wideband(0xBA00u, 2u, 1u) ||
        lo_divider_ok_wideband(0xBA00u, 1u, 0u))
        return fail("wideband lo_divider_ok_wideband mismatch");
    if (!lo_divider_ok_for_mode(0, 0xB100u, 1u, 1u) ||
        !lo_divider_ok_for_mode(1, 0xBA00u, 1u, 1u) ||
        lo_divider_ok_for_mode(1, 0xB100u, 1u, 1u))
        return fail("lo_divider_ok_for_mode mismatch");

    return 0;
}

int main(void)
{
    if (test_ddc_and_phase_step() != 0)
        return 1;
    if (test_am_demod_and_orthogonality() != 0)
        return 1;
    if (test_dnr_ulaw_b64_cli_and_divider() != 0)
        return 1;
    printf("am_radio_dsp: OK\n");
    return 0;
}
