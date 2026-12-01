#include "ats_mini_ui.h"
#include "si4732_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond)                                                               \
    do {                                                                          \
        if (!(cond)) {                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
            exit(1);                                                              \
        }                                                                         \
    } while (0)

static void test_si4732_builders_and_parsers(void)
{
    uint8_t buf[8];

    CHECK(si4732_build_power_up_am(buf) == 3u);
    CHECK(buf[0] == 0x01u && buf[1] == 0x11u && buf[2] == 0x05u);

    CHECK(si4732_build_power_up_ssb_patch(buf) == 3u);
    CHECK(buf[0] == 0x01u && buf[1] == 0x31u && buf[2] == 0x05u);

    CHECK(si4732_build_power_down(buf) == 1u && buf[0] == 0x11u);
    CHECK(si4732_build_get_rev(buf) == 1u && buf[0] == 0x10u);

    /* 225 kHz AM tune */
    CHECK(si4732_build_am_tune_freq(buf, 225u) == 6u);
    CHECK(buf[0] == 0x40u && buf[1] == 0x00u && buf[2] == 0x00u && buf[3] == 225u);

    /* Frequency clamping */
    CHECK(si4732_build_am_tune_freq(buf, 10u) == 6u);
    CHECK(buf[2] == 0x00u && buf[3] == 150u);
    CHECK(si4732_build_am_tune_freq(buf, 60000u) == 6u);
    CHECK(((uint16_t)buf[2] << 8 | buf[3]) == 30000u);

    /* 224 kHz USB SSB tune for e-CzasPL */
    CHECK(si4732_build_ssb_tune_freq(buf, 224u, true) == 6u);
    CHECK(buf[0] == 0x40u && buf[1] == 0x80u && buf[2] == 0x00u && buf[3] == 224u);
    CHECK(si4732_build_ssb_tune_freq(buf, 224u, false) == 6u);
    CHECK(buf[1] == 0x40u);

    /* Negative & positive BFO encoding (two's complement) */
    CHECK(si4732_build_ssb_bfo(buf, -100) == 6u);
    CHECK(buf[0] == 0x12u && buf[2] == 0x01u && buf[3] == 0x00u);
    CHECK((int16_t)(((uint16_t)buf[4] << 8) | buf[5]) == -100);
    CHECK(si4732_build_ssb_bfo(buf, 25000) == 6u);
    CHECK((int16_t)(((uint16_t)buf[4] << 8) | buf[5]) == SI4732_BFO_MAX_HZ);

    /* Volume clamping & mute */
    CHECK(si4732_build_volume(buf, 99u) == 6u);
    CHECK(buf[5] == 63u);
    CHECK(si4732_build_hard_mute(buf, true, false) == 6u);
    CHECK(buf[5] == 0x02u);

    /* SSB mode disables AFC (bit 12) */
    CHECK(si4732_build_ssb_mode(buf, 1u, true, true) == 6u);
    uint16_t mode_val = (uint16_t)(((uint16_t)buf[4] << 8) | buf[5]);
    CHECK((mode_val & (1u << 12)) != 0u);
    CHECK((mode_val & (1u << 7)) != 0u);
    CHECK((mode_val & (1u << 4)) != 0u);
    CHECK((mode_val & 0x0Fu) == 1u);

    /* GET_REV parser */
    const uint8_t rev_ok[9] = {0x80u, 32u, '3', '0', 0x01u, 0x02u, '4', '0', 'A'};
    si4732_rev_t rev;
    CHECK(si4732_parse_rev(rev_ok, &rev));
    CHECK(rev.part_number == 32u && rev.patch_id == 0x0102u && rev.chip_rev == 'A');
    const uint8_t rev_err[9] = {0xC0u, 32u, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!si4732_parse_rev(rev_err, &rev));

    /* RSQ status parser */
    const uint8_t rsq_ok[8] = {0x81u, 0x00u, 0x09u, 0x00u, 54u, 22u, 0x00u, 0x00u};
    si4732_rsq_t rsq;
    CHECK(si4732_parse_rsq(rsq_ok, &rsq));
    CHECK(rsq.valid && rsq.soft_mute && rsq.rssi_dbuv == 54u && rsq.snr_db == 22u);
}

static void test_si4732_patch_validation_and_hex(void)
{
    /* Standard IEEE CRC32 check vector "123456789" -> 0xCBF43926 */
    const uint8_t vec[9] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(si4732_crc32(vec, sizeof(vec)) == 0xCBF43926u);

    /* Synthetic valid 16-byte patch structure (0x15 + 0x16 opcodes) */
    const uint8_t good_patch[16] = {
        0x15u, 0x00u, 0x00u, 0x04u, 0xCAu, 0x00u, 0x00u, 0x00u,
        0x16u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u,
    };
    uint32_t crc = si4732_crc32(good_patch, sizeof(good_patch));
    CHECK(si4732_patch_validate(good_patch, sizeof(good_patch), crc, true));
    CHECK(!si4732_patch_validate(good_patch, sizeof(good_patch), crc ^ 1u, true));
    CHECK(!si4732_patch_validate(good_patch, 12u, 0u, false)); /* not multiple of 8 */

    uint8_t bad_patch[8] = {0x99u, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!si4732_patch_validate(bad_patch, sizeof(bad_patch), 0u, false));

    /* Hex decoder */
    uint8_t decoded[16];
    int n = si4732_hex_decode("15 00:00,04 CA000000", decoded, sizeof(decoded));
    CHECK(n == 8);
    CHECK(decoded[0] == 0x15u && decoded[4] == 0xCAu);
    CHECK(si4732_hex_decode("123", decoded, sizeof(decoded)) == -1);
    CHECK(si4732_hex_decode("ZZ", decoded, sizeof(decoded)) == -1);
}

static void test_encoder_and_ui_state(void)
{
    ats_encoder_t enc;
    ats_encoder_init(&enc, false, false, false);

    /* One full CW detent: 00 -> 10 -> 11 -> 01 -> 00 */
    CHECK(ats_encoder_update_quad(&enc, true, false) == 0);
    CHECK(ats_encoder_update_quad(&enc, true, true) == 0);
    CHECK(ats_encoder_update_quad(&enc, false, true) == 0);
    CHECK(ats_encoder_update_quad(&enc, false, false) == 1);

    /* One full CCW detent: 00 -> 01 -> 11 -> 10 -> 00 */
    CHECK(ats_encoder_update_quad(&enc, false, true) == 0);
    CHECK(ats_encoder_update_quad(&enc, true, true) == 0);
    CHECK(ats_encoder_update_quad(&enc, true, false) == 0);
    CHECK(ats_encoder_update_quad(&enc, false, false) == -1);

    /* Short press (120 ms) with bounce rejection */
    CHECK(ats_encoder_update_btn(&enc, true, 100u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, true, 130u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, false, 200u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, false, 230u) == ATS_BTN_SHORT);

    /* Long press (>= 800 ms) */
    CHECK(ats_encoder_update_btn(&enc, true, 1000u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, true, 1030u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, true, 1850u) == ATS_BTN_LONG);
    /* Release after long press must NOT also fire short press */
    CHECK(ats_encoder_update_btn(&enc, false, 2000u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, false, 2050u) == ATS_BTN_NONE);

    /* UI state cycling */
    ats_ui_state_t ui;
    ats_ui_init(&ui);
    CHECK(ui.mode == ATS_MODE_JEDYNKA_AM);
    CHECK(ats_ui_effective_freq_khz(&ui) == 225u);

    ats_ui_on_rotate(&ui, 2); /* BFO +20 Hz */
    CHECK(ui.bfo_hz == SI4732_ECZAS_BFO_DEFAULT + 20);

    ats_ui_on_button(&ui, ATS_BTN_SHORT); /* -> VOL */
    CHECK(ui.active_param == ATS_PARAM_VOL);
    ats_ui_on_rotate(&ui, 5);
    CHECK(ui.volume == 55u);

    ats_ui_on_button(&ui, ATS_BTN_SHORT); /* -> MODE */
    ats_ui_on_rotate(&ui, -1);           /* -> ECZAS_SSB */
    CHECK(ui.mode == ATS_MODE_ECZAS_SSB);
    CHECK(ats_ui_effective_freq_khz(&ui) == 224u);

    ats_ui_on_button(&ui, ATS_BTN_LONG);  /* -> DIAG view */
    CHECK(ui.view == ATS_VIEW_DIAG);

    /* Battery curve monotonicity */
    CHECK(ats_battery_mv_to_pct(3100u) == 0u);
    CHECK(ats_battery_mv_to_pct(4200u) == 100u);
    uint8_t prev = 0u;
    for (uint16_t mv = 3200u; mv <= 4200u; mv += 20u) {
        uint8_t pct = ats_battery_mv_to_pct(mv);
        CHECK(pct >= prev);
        prev = pct;
    }
}

static void test_strip_renderer_and_telemetry(void)
{
    ats_ui_state_t ui;
    ats_ui_init(&ui);
    ui.mode = ATS_MODE_ECZAS_SSB;

    ats_ui_telemetry_t tel;
    memset(&tel, 0, sizeof(tel));
    tel.has_time = true;
    tel.year = 2026u;
    tel.month = 6u;
    tel.day = 15u;
    tel.hour = 12u;
    tel.minute = 34u;
    tel.second = 56u;
    tel.is_cest = true;
    tel.fix_ok = true;
    tel.cnr_db = 24.5f;
    tel.rssi_dbuv = 48u;
    tel.snr_db = 19u;
    tel.adc_rms_pct = 62u;
    tel.vbat_mv = 3980u;
    tel.si4732_ok = true;
    tel.patch_loaded = true;
    snprintf(tel.panel_name, sizeof(tel.panel_name), "ST7789");

    uint16_t strip[ATS_LCD_W * 17];
    int non_bg_clock = 0;
    for (int y = 0; y < ATS_LCD_H; y += 17) {
        ats_ui_render_strip(&ui, &tel, y, 17, strip, false);
        for (int i = 0; i < ATS_LCD_W * 17; ++i) {
            if (strip[i] != strip[0]) {
                non_bg_clock++;
            }
        }
    }
    CHECK(non_bg_clock > 5000);

    ui.view = ATS_VIEW_DIAG;
    int non_bg_diag = 0;
    for (int y = 0; y < ATS_LCD_H; y += 17) {
        ats_ui_render_strip(&ui, &tel, y, 17, strip, true);
        for (int i = 0; i < ATS_LCD_W * 17; ++i) {
            if (strip[i] != strip[0]) {
                non_bg_diag++;
            }
        }
    }
    CHECK(non_bg_diag > 3000);

    char line[256];
    size_t len = ats_format_telemetry_line(line, sizeof(line), &ui, &tel);
    CHECK(len > 40u);
    CHECK(strstr(line, "ATS mode=ECZAS-SSB freq=224") != NULL);
    CHECK(strstr(line, "panel=ST7789") != NULL);
    CHECK(strstr(line, "patch=1") != NULL);
}

int main(void)
{
    test_si4732_builders_and_parsers();
    test_si4732_patch_validation_and_hex();
    test_encoder_and_ui_state();
    test_strip_renderer_and_telemetry();
    printf("test_ats_mini: ALL PASSED\n");
    return 0;
}
