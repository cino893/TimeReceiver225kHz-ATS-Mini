#include "ats_mini_font.h"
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
    CHECK(si4732_build_get_int_status(buf) == 1u && buf[0] == SI4732_CMD_GET_INT_STATUS);
    CHECK(si4732_status_has_stc(0x81u));
    CHECK(!si4732_status_has_stc(0x80u)); /* CTS without STCINT */
    CHECK(!si4732_status_has_stc(0x01u)); /* STCINT without CTS */
    CHECK(!si4732_status_has_stc(0xC1u)); /* ERR bit set */

    CHECK(si4732_build_am_deemphasis(buf, SI4732_AM_DEEMPHASIS_50US) == 6u);
    CHECK(buf[0] == 0x12u && buf[2] == 0x31u && buf[3] == 0x00u && buf[4] == 0x00u && buf[5] == 0x01u);

    CHECK(si4732_build_am_avc_max_gain(buf, SI4732_AM_AVC_MAX_GAIN_LW) == 6u);
    CHECK(buf[0] == 0x12u && buf[2] == 0x31u && buf[3] == 0x03u && buf[4] == 0x78u && buf[5] == 0x00u);

    CHECK(si4732_build_am_tune_freq(buf, 225u) == 6u);
    CHECK(buf[0] == 0x40u && buf[1] == 0x00u && buf[2] == 0x00u && buf[3] == 225u);

    CHECK(si4732_build_am_tune_freq(buf, 10u) == 6u);
    CHECK(buf[2] == 0x00u && buf[3] == 150u);
    CHECK(si4732_build_am_tune_freq(buf, 60000u) == 6u);
    CHECK(((uint16_t)buf[2] << 8 | buf[3]) == 30000u);

    CHECK(si4732_build_ssb_tune_freq(buf, 224u, true) == 6u);
    CHECK(buf[0] == 0x40u && buf[1] == 0x80u && buf[2] == 0x00u && buf[3] == 224u);
    CHECK(si4732_build_ssb_tune_freq(buf, 224u, false) == 6u);
    CHECK(buf[1] == 0x40u);

    CHECK(si4732_build_ssb_bfo(buf, -100) == 6u);
    CHECK(buf[0] == 0x12u && buf[2] == 0x01u && buf[3] == 0x00u);
    CHECK((int16_t)(((uint16_t)buf[4] << 8) | buf[5]) == -100);
    CHECK(si4732_build_ssb_bfo(buf, 25000) == 6u);
    CHECK((int16_t)(((uint16_t)buf[4] << 8) | buf[5]) == SI4732_BFO_MAX_HZ);

    CHECK(si4732_build_volume(buf, 99u) == 6u);
    CHECK(buf[5] == 63u);
    CHECK(si4732_build_hard_mute(buf, true, false) == 6u);
    CHECK(buf[5] == 0x02u);

    /* C2: Verified AN332 / pu2clr SSB_MODE (0x0101) bit layout */
    CHECK(SI4732_ECZAS_BFO_DEFAULT == -11);
    CHECK(SI4732_ECZAS_FIXED_VOL == 58u);
    CHECK(si4732_build_ssb_mode(buf, 1u, true, true) == 6u);
    uint16_t mode_val = (uint16_t)(((uint16_t)buf[4] << 8) | buf[5]);
    CHECK(mode_val == 0x9011u);
    CHECK((mode_val & SI4732_SSB_MODE_DSP_AFCDIS) != 0u);  /* bit 15 = 1 (SSB, AFC off) */
    CHECK((mode_val & SI4732_SSB_MODE_AVCEN) != 0u);       /* bit 12 = 1 */
    CHECK(((mode_val >> SI4732_SSB_MODE_SBCUTFLT_SH) & 0x0Fu) == 1u); /* bits 7:4 = 1 */
    CHECK((mode_val & SI4732_SSB_MODE_AUDIOBW_MASK) == 1u);/* bits 3:0 = 1 (2.2 kHz) */

    CHECK(si4732_build_ssb_mode(buf, 1u, false, true) == 6u);
    CHECK((uint16_t)(((uint16_t)buf[4] << 8) | buf[5]) == 0x8011u);

    CHECK(si4732_build_ssb_mode(buf, 1u, false, false) == 6u);
    CHECK((uint16_t)(((uint16_t)buf[4] << 8) | buf[5]) == 0x8001u);

    const uint8_t rev_ok[9] = {0x80u, 32u, '3', '0', 0x01u, 0x02u, '4', '0', 'A'};
    si4732_rev_t rev;
    CHECK(si4732_parse_rev(rev_ok, &rev));
    CHECK(rev.part_number == 32u && rev.patch_id == 0x0102u && rev.chip_rev == 'A');
    const uint8_t rev_err[9] = {0xC0u, 32u, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!si4732_parse_rev(rev_err, &rev));

    const uint8_t rsq_ok[8] = {0x81u, 0x00u, 0x09u, 0x00u, 54u, 22u, 0x00u, 0x00u};
    si4732_rsq_t rsq;
    CHECK(si4732_parse_rsq(rsq_ok, &rsq));
    CHECK(rsq.valid && rsq.soft_mute && rsq.rssi_dbuv == 54u && rsq.snr_db == 22u);
}

static void test_si4732_patch_validation_and_hex(void)
{
    const uint8_t vec[9] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(si4732_crc32(vec, sizeof(vec)) == 0xCBF43926u);

    const uint8_t good_patch[16] = {
        0x15u, 0x00u, 0x00u, 0x04u, 0xCAu, 0x00u, 0x00u, 0x00u,
        0x16u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u,
    };
    uint32_t crc = si4732_crc32(good_patch, sizeof(good_patch));
    CHECK(si4732_patch_validate(good_patch, sizeof(good_patch), crc, true));
    CHECK(!si4732_patch_validate(good_patch, sizeof(good_patch), crc ^ 1u, true));
    CHECK(!si4732_patch_validate(good_patch, 12u, 0u, false));

    uint8_t bad_patch[8] = {0x99u, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!si4732_patch_validate(bad_patch, sizeof(bad_patch), 0u, false));

    uint8_t decoded[16];
    int n = si4732_hex_decode("15 00:00,04 CA000000", decoded, sizeof(decoded));
    CHECK(n == 8);
    CHECK(decoded[0] == 0x15u && decoded[4] == 0xCAu);
    CHECK(si4732_hex_decode("123", decoded, sizeof(decoded)) == -1);
    CHECK(si4732_hex_decode("ZZ", decoded, sizeof(decoded)) == -1);
}

static int glyph_popcount(const ats_glyph_t *g)
{
    int px = 0;
    for (int r = 0; r < ATS_FONT_H; ++r) {
        uint8_t bits = g->rows[r];
        while (bits != 0u) {
            px += (int)(bits & 1u);
            bits >>= 1;
        }
    }
    return px;
}

static void test_polish_utf8_font(void)
{
    /* All 18 Polish diacritic letters + degree, plus-minus (M9), micro, right/left arrows */
    static const char *pl_all = "ĄĆĘŁŃÓŚŹŻąćęłńóśźż°±µ→←";
    static const uint32_t expected_cps[23] = {
        0x0104u, 0x0106u, 0x0118u, 0x0141u, 0x0143u, 0x00D3u, 0x015Au, 0x0179u, 0x017Bu,
        0x0105u, 0x0107u, 0x0119u, 0x0142u, 0x0144u, 0x00F3u, 0x015Bu, 0x017Au, 0x017Cu,
        0x00B0u, 0x00B1u, 0x00B5u, 0x2192u, 0x2190u
    };

    const ats_glyph_t *qmark = ats_font_lookup('?');
    const char *p = pl_all;
    for (int i = 0; i < 23; ++i) {
        uint32_t cp = ats_utf8_next(&p);
        CHECK(cp == expected_cps[i]);
        const ats_glyph_t *g = ats_font_lookup(cp);
        CHECK(g != NULL);
        CHECK(g != qmark);
        CHECK(glyph_popcount(g) >= 6);
    }
    CHECK(ats_utf8_next(&p) == 0u);

    /* UTF-8 character width measurement (Głośność = 8 glyphs, not 11 bytes!) */
    int w1 = ats_font_measure_px("Głośność", 1);
    CHECK(w1 == 8 * ATS_FONT_ADV - 1);
    int w2 = ats_font_measure_px("Głośność", 2);
    CHECK(w2 == (8 * ATS_FONT_ADV - 1) * 2);

    /* Malformed UTF-8 byte gracefully decodes to '?' without hanging */
    const char bad_utf8[3] = {(char)0xFF, 'A', '\0'};
    const char *bp = bad_utf8;
    CHECK(ats_utf8_next(&bp) == (uint32_t)'?');
    CHECK(ats_utf8_next(&bp) == (uint32_t)'A');
    CHECK(ats_utf8_next(&bp) == 0u);
}

static void test_polish_weekday_sakamoto(void)
{
    CHECK(strcmp(ats_polish_weekday(2026u, 1u, 4u),  "Niedziela") == 0);
    CHECK(strcmp(ats_polish_weekday(2026u, 6u, 15u), "Poniedziałek") == 0);
    CHECK(strcmp(ats_polish_weekday(2026u, 12u, 1u), "Wtorek") == 0);
    CHECK(strcmp(ats_polish_weekday(2026u, 7u, 15u), "Środa") == 0);
    CHECK(strcmp(ats_polish_weekday(2024u, 2u, 29u), "Czwartek") == 0); /* leap day */
    CHECK(strcmp(ats_polish_weekday(2026u, 5u, 1u),  "Piątek") == 0);
    CHECK(strcmp(ats_polish_weekday(2026u, 1u, 3u),  "Sobota") == 0);
}

static void test_encoder_hardware_and_screens(void)
{
    ats_encoder_t enc;
    ats_encoder_init(&enc, true, true, false); /* real pull-up detent rest state AB=11 */

    /* H6: One full CW detent from rest 11: 11 -> 01 -> 00 -> 10 -> 11 */
    CHECK(ats_encoder_update_quad(&enc, false, true) == 0);
    CHECK(ats_encoder_update_quad(&enc, false, false) == 0);
    CHECK(ats_encoder_update_quad(&enc, true, false) == 0);
    CHECK(ats_encoder_update_quad(&enc, true, true) == 1);

    /* One full CCW detent from rest 11: 11 -> 10 -> 00 -> 01 -> 11 */
    CHECK(ats_encoder_update_quad(&enc, true, false) == 0);
    CHECK(ats_encoder_update_quad(&enc, false, false) == 0);
    CHECK(ats_encoder_update_quad(&enc, false, true) == 0);
    CHECK(ats_encoder_update_quad(&enc, true, true) == -1);

    /* H6: Rest-state (11) bounce resync — repeated single-edge glitches never drift */
    for (int i = 0; i < 10; ++i) {
        CHECK(ats_encoder_update_quad(&enc, false, true) == 0);
        CHECK(ats_encoder_update_quad(&enc, true, true) == 0);
    }
    CHECK(enc.accum == 0);

    /* H6: Half-step encoder mode (±2 transitions per detent) */
    enc.half_step = true;
    CHECK(ats_encoder_update_quad(&enc, false, true) == 0);
    CHECK(ats_encoder_update_quad(&enc, false, false) == 1);
    CHECK(ats_encoder_update_quad(&enc, true, false) == 0);
    CHECK(ats_encoder_update_quad(&enc, true, true) == 1);
    enc.half_step = false;

    /* Short press (120 ms) with bounce rejection */
    CHECK(ats_encoder_update_btn(&enc, true, 100u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, true, 130u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, false, 200u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, false, 230u) == ATS_BTN_SHORT);

    /* Long press (>= 650 ms) */
    CHECK(ats_encoder_update_btn(&enc, true, 1000u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, true, 1030u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, true, 1690u) == ATS_BTN_LONG);
    /* Release after long press must NOT also fire short press */
    CHECK(ats_encoder_update_btn(&enc, false, 1800u) == ATS_BTN_NONE);
    CHECK(ats_encoder_update_btn(&enc, false, 1850u) == ATS_BTN_NONE);

    /* Boot defaults: ALL optional toggles strictly OFF (WYŁ), default BFO = -11 Hz */
    ats_ui_state_t ui;
    ats_ui_init(&ui);
    CHECK(ui.view == ATS_VIEW_CLOCK);
    CHECK(ui.mode == ATS_MODE_JEDYNKA_AM);
    CHECK(ui.bfo_hz == -11);
    CHECK(ui.wifi_on == false);
    CHECK(ui.dnr_on == false);
    CHECK(ui.usb_audio_on == false);
    CHECK(ui.speaker_on == true);
    CHECK(ui.enc_half_step == false);
    CHECK(ats_ui_effective_freq_khz(&ui) == 225u);
    (void)ats_ui_take_actions(&ui);

    /* Clock screen: rotate adjusts volume */
    uint32_t act = ats_ui_on_rotate(&ui, 3);
    CHECK((act & ATS_ACT_RADIO_APPLY) != 0u);
    CHECK(ui.volume == 51u);

    /* Long press cycles live screens: CLOCK -> RADIO -> ANTENNA -> CLOCK */
    (void)ats_ui_on_button(&ui, ATS_BTN_LONG);
    CHECK(ui.view == ATS_VIEW_RADIO);
    (void)ats_ui_on_button(&ui, ATS_BTN_LONG);
    CHECK(ui.view == ATS_VIEW_ANTENNA);

    /* H3: Antenna screen adjusts BFO in +/-5 Hz steps clamped to +/-100 Hz */
    act = ats_ui_on_rotate(&ui, 2);
    CHECK((act & ATS_ACT_RADIO_APPLY) != 0u);
    CHECK(ui.bfo_hz == SI4732_ECZAS_BFO_DEFAULT + 2 * ATS_BFO_UI_STEP_HZ);
    for (int i = 0; i < 40; ++i) {
        (void)ats_ui_on_rotate(&ui, 1);
    }
    CHECK(ui.bfo_hz == ATS_BFO_ANT_MAX_HZ);
    for (int i = 0; i < 60; ++i) {
        (void)ats_ui_on_rotate(&ui, -1);
    }
    CHECK(ui.bfo_hz == ATS_BFO_ANT_MIN_HZ);

    (void)ats_ui_on_button(&ui, ATS_BTN_LONG);
    CHECK(ui.view == ATS_VIEW_CLOCK);
}

static void test_eczas_tab_and_menu_checkboxes(void)
{
    ats_ui_state_t ui;
    ats_ui_init(&ui);
    (void)ats_ui_take_actions(&ui);

    /* Short click from Clock opens MENU PROJEKTU at item 0 (Zakładka e-CzasPL) */
    (void)ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.view == ATS_VIEW_MENU);
    CHECK(ui.menu_cursor == ATS_MENU_ECZAS_TAB);

    /* Short click opens dedicated ZAKŁADKA e-CzasPL */
    (void)ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.view == ATS_VIEW_ECZAS_TAB);
    CHECK(ui.eczas_cursor == ATS_ECZAS_HTTP_WIFI);

    /* Checkbox 0: Serwer HTTP + Wi-Fi -> ON then OFF */
    uint32_t act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.wifi_on == true);
    CHECK(act == (uint32_t)ATS_ACT_WIFI_TOGGLE);
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.wifi_on == false);
    CHECK(act == (uint32_t)ATS_ACT_WIFI_TOGGLE);

    /* Checkbox 1: Wycinanie szumów (DNR) */
    (void)ats_ui_on_rotate(&ui, 1);
    CHECK(ui.eczas_cursor == ATS_ECZAS_DNR);
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.dnr_on == true);
    CHECK(act == (uint32_t)ATS_ACT_DNR_TOGGLE);

    /* Checkbox 2: Audio przez USB */
    (void)ats_ui_on_rotate(&ui, 1);
    CHECK(ui.eczas_cursor == ATS_ECZAS_USB_AUDIO);
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.usb_audio_on == true);
    CHECK(act == (uint32_t)ATS_ACT_USB_AUDIO_TOGGLE);

    /* Checkbox 3: Głośnik wewnętrzny */
    (void)ats_ui_on_rotate(&ui, 1);
    CHECK(ui.eczas_cursor == ATS_ECZAS_SPEAKER);
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.speaker_on == false);
    CHECK((act & ATS_ACT_SPEAKER_TOGGLE) != 0u);
    CHECK((act & ATS_ACT_RADIO_APPLY) != 0u);

    /* Scroll down to Strojenie Anteny (verifies eczas_scroll) & jump there */
    (void)ats_ui_on_rotate(&ui, 1); /* ATS_ECZAS_OPEN_CLOCK */
    (void)ats_ui_on_rotate(&ui, 1); /* ATS_ECZAS_OPEN_ANTENNA */
    CHECK(ui.eczas_cursor == ATS_ECZAS_OPEN_ANTENNA);
    CHECK(ui.eczas_scroll >= 2u);
    (void)ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.view == ATS_VIEW_ANTENNA);

    /* Re-enter Menu -> e-CzasPL tab -> Long press exits back to MENU */
    (void)ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.view == ATS_VIEW_MENU);
    (void)ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.view == ATS_VIEW_ECZAS_TAB);
    (void)ats_ui_on_button(&ui, ATS_BTN_LONG);
    CHECK(ui.view == ATS_VIEW_MENU);

    /* In MENU: cycle Tryb pracy (AM -> LW -> e-CzasPL defaults speaker OFF — H2!) */
    (void)ats_ui_on_rotate(&ui, 1); /* ATS_MENU_MODE */
    ui.speaker_on = true;
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.mode == ATS_MODE_LW_TUNE);
    CHECK(ui.speaker_on == true);
    CHECK((act & ATS_ACT_MODE_CHANGED) != 0u);
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.mode == ATS_MODE_ECZAS_SSB);
    CHECK(ui.speaker_on == false); /* H2: entering e-CzasPL turns speaker off by default */

    (void)ats_ui_on_rotate(&ui, 1); /* ATS_MENU_WIFI */
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.wifi_on == true);
    CHECK(act == (uint32_t)ATS_ACT_WIFI_TOGGLE);

    /* Scroll down to Jasność ekranu (ATS_MENU_BACKLIGHT = 9) and edit */
    for (int i = 0; i < 7; ++i) {
        (void)ats_ui_on_rotate(&ui, 1);
    }
    CHECK(ui.menu_cursor == ATS_MENU_BACKLIGHT);
    CHECK(ui.menu_scroll == 5u);
    (void)ats_ui_on_button(&ui, ATS_BTN_SHORT); /* enter edit */
    CHECK(ui.menu_editing == true);
    act = ats_ui_on_rotate(&ui, 2); /* 80% -> 100% */
    CHECK(ui.backlight_pct == 100u);
    CHECK(act == (uint32_t)ATS_ACT_BACKLIGHT_APPLY);
    (void)ats_ui_on_button(&ui, ATS_BTN_SHORT); /* exit edit */
    CHECK(ui.menu_editing == false);

    /* Move to Obrót ekranu (ATS_MENU_ROTATION = 10) and toggle 0° <-> 180° */
    (void)ats_ui_on_rotate(&ui, 1);
    CHECK(ui.menu_cursor == ATS_MENU_ROTATION);
    CHECK(strcmp(ats_menu_item_label_pl(ATS_MENU_ROTATION), "Obrót ekranu") == 0);
    ui.dirty_rotation = false;
    CHECK(ui.rotate_180 == false);
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.rotate_180 == true);
    CHECK(ui.dirty_rotation == true);
    CHECK(act == (uint32_t)ATS_ACT_ROTATION_APPLY);
    ui.dirty_rotation = false;
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.rotate_180 == false);
    CHECK(ui.dirty_rotation == true);
    CHECK(act == (uint32_t)ATS_ACT_ROTATION_APPLY);

    /* H6: Move to Enkoder (ATS_MENU_ENCODER = 11) and toggle Pełny <-> Półkrok */
    (void)ats_ui_on_rotate(&ui, 1);
    CHECK(ui.menu_cursor == ATS_MENU_ENCODER);
    CHECK(strcmp(ats_menu_item_label_pl(ATS_MENU_ENCODER), "Enkoder") == 0);
    CHECK(ui.enc_half_step == false);
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.enc_half_step == true);
    CHECK(act == (uint32_t)ATS_ACT_ENCODER_APPLY);
    act = ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.enc_half_step == false);

    /* Move to Powrót and click -> exits menu back to prev_view (ANTENNA) */
    (void)ats_ui_on_rotate(&ui, 1);
    CHECK(ui.menu_cursor == ATS_MENU_BACK);
    (void)ats_ui_on_button(&ui, ATS_BTN_SHORT);
    CHECK(ui.view == ATS_VIEW_ANTENNA);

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

static void test_audio_decimator_and_dnr(void)
{
    ats_audio_decim_t dec;
    ats_audio_decim_init(&dec);
    int emitted = 0;
    int16_t last_pcm = 0;
    /* Feed 50 samples of constant DC + slight AC -> should emit exactly 10 samples (5:1) */
    for (int i = 0; i < 50; ++i) {
        int16_t raw = (int16_t)(2000 + ((i % 10 < 5) ? 40 : -40));
        int16_t pcm = 0;
        if (ats_audio_decim_push(&dec, raw, false, &pcm)) {
            emitted++;
            last_pcm = pcm;
        }
    }
    CHECK(emitted == 10);
    (void)last_pcm;

    /* Impulse spike with DNR enabled should be clamped below unclamped magnitude */
    ats_audio_decim_t dec_clean, dec_dnr;
    ats_audio_decim_init(&dec_clean);
    ats_audio_decim_init(&dec_dnr);
    for (int i = 0; i < 100; ++i) {
        int16_t dummy = 0;
        (void)ats_audio_decim_push(&dec_clean, 2000, false, &dummy);
        (void)ats_audio_decim_push(&dec_dnr, 2000, true, &dummy);
    }
    int16_t p_raw = 0, p_dnr = 0;
    for (int i = 0; i < 5; ++i) {
        (void)ats_audio_decim_push(&dec_clean, 3900, false, &p_raw);
        (void)ats_audio_decim_push(&dec_dnr, 3900, true, &p_dnr);
    }
    CHECK(abs((int)p_dnr) < abs((int)p_raw));

    /* C1: Direct 1:1 8 kS/s audio conditioner (ATS-Mini V4 RTC oneshot mode) */
    ats_audio_decim_t d8_clean, d8_dnr;
    ats_audio_decim_init(&d8_clean);
    ats_audio_decim_init(&d8_dnr);
    /* Settle DC blocker (tau=64 samples) & DNR envelope (tau=32 samples) over 64 ms */
    for (int i = 0; i < 512; ++i) {
        (void)ats_audio_process_8k_sample(&d8_clean, 2000, false);
        (void)ats_audio_process_8k_sample(&d8_dnr, 2000, true);
    }
    int16_t s_raw = ats_audio_process_8k_sample(&d8_clean, 3900, false);
    int16_t s_dnr = ats_audio_process_8k_sample(&d8_dnr, 3900, true);
    CHECK(abs((int)s_dnr) < abs((int)s_raw));
}

static uint32_t render_full_frame_checksum(const ats_ui_state_t *ui,
                                           const ats_ui_telemetry_t *tel,
                                           bool swap_bytes,
                                           int *non_bg_out)
{
    uint16_t strip[ATS_LCD_W * 17];
    uint32_t hash = 2166136261u;
    int non_bg = 0;
    for (int y = 0; y < ATS_LCD_H; y += 17) {
        ats_ui_render_strip(ui, tel, y, 17, strip, swap_bytes);
        uint16_t bg = strip[0];
        for (int i = 0; i < ATS_LCD_W * 17; ++i) {
            if (strip[i] != bg) {
                non_bg++;
            }
            hash ^= strip[i];
            hash *= 16777619u;
        }
    }
    if (non_bg_out != NULL) {
        *non_bg_out = non_bg;
    }
    return hash;
}

static void test_strip_renderer_all_views_and_telemetry(void)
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
    tel.ssb_active = true;
    snprintf(tel.panel_name, sizeof(tel.panel_name), "ST7789");

    int non_bg = 0;

    /* Screen 1: Zegar Atomowy */
    ui.view = ATS_VIEW_CLOCK;
    uint32_t h_clk_ssb = render_full_frame_checksum(&ui, &tel, false, &non_bg);
    CHECK(non_bg > 5000);

    /* H4: patch loaded but SSB not running (boot fell back to 225 kHz AM):
     * the footer must not claim the pinned SSB ADC level. */
    tel.ssb_active = false;
    uint32_t h_clk_ssb_fallback = render_full_frame_checksum(&ui, &tel, false, &non_bg);
    CHECK(h_clk_ssb != h_clk_ssb_fallback);
    tel.ssb_active = true;

    /* Screen 2: PR Jedynka 225 kHz */
    ui.view = ATS_VIEW_RADIO;
    (void)render_full_frame_checksum(&ui, &tel, true, &non_bg);
    CHECK(non_bg > 5000);

    /* Screen 3: Strojenie Anteny */
    ui.view = ATS_VIEW_ANTENNA;
    (void)render_full_frame_checksum(&ui, &tel, true, &non_bg);
    CHECK(non_bg > 5000);

    /* Screen 4: Menu Projektu (scrolled + Wi-Fi ON with IP + rotation 0° vs 180°) */
    ui.view = ATS_VIEW_MENU;
    ui.wifi_on = true;
    tel.wifi_state = ATS_WIFI_CONNECTED;
    tel.wifi_paused_adc = true;
    snprintf(tel.wifi_ip, sizeof(tel.wifi_ip), "192.168.1.42");
    uint32_t h_menu_top = render_full_frame_checksum(&ui, &tel, false, &non_bg);
    CHECK(non_bg > 5000);
    ui.menu_cursor = ATS_MENU_BACKLIGHT;
    ui.menu_scroll = 5u;
    ui.menu_editing = true;
    uint32_t h_menu_edit = render_full_frame_checksum(&ui, &tel, false, &non_bg);
    CHECK(h_menu_top != h_menu_edit);

    ui.menu_editing = false;
    ui.menu_cursor = ATS_MENU_ROTATION;
    ui.menu_scroll = 6u;
    ui.rotate_180 = false;
    uint32_t h_rot_0 = render_full_frame_checksum(&ui, &tel, false, &non_bg);
    ui.rotate_180 = true;
    uint32_t h_rot_180 = render_full_frame_checksum(&ui, &tel, false, &non_bg);
    CHECK(h_rot_0 != h_rot_180);

    /* Screen 5: Zakładka e-CzasPL (verify checkbox toggle changes rendered frame!) */
    ui.view = ATS_VIEW_ECZAS_TAB;
    ui.dnr_on = false;
    uint32_t h_tab_dnr_off = render_full_frame_checksum(&ui, &tel, false, &non_bg);
    CHECK(non_bg > 5000);
    ui.dnr_on = true;
    uint32_t h_tab_dnr_on = render_full_frame_checksum(&ui, &tel, false, &non_bg);
    CHECK(h_tab_dnr_off != h_tab_dnr_on);

    /* H4: Honest clock screen in AM mode vs no-patch SSB mode (distinct frames!) */
    ats_ui_state_t ui_h4;
    ats_ui_init(&ui_h4);
    ats_ui_telemetry_t tel_h4;
    memset(&tel_h4, 0, sizeof(tel_h4));
    tel_h4.si4732_ok = true;
    tel_h4.patch_loaded = false;
    ui_h4.view = ATS_VIEW_CLOCK;
    ui_h4.mode = ATS_MODE_JEDYNKA_AM;
    uint32_t h_clk_am = render_full_frame_checksum(&ui_h4, &tel_h4, false, &non_bg);
    CHECK(non_bg > 3000);
    ui_h4.mode = ATS_MODE_ECZAS_SSB;
    uint32_t h_clk_nopatch = render_full_frame_checksum(&ui_h4, &tel_h4, false, &non_bg);
    CHECK(non_bg > 3000);
    CHECK(h_clk_am != h_clk_nopatch);

    /* M7: Honest DNR labels clarify USB/PCM scope */
    CHECK(strstr(ats_menu_item_label_pl(ATS_MENU_DNR), "USB") != NULL);
    CHECK(strstr(ats_eczas_tab_label_pl(ATS_ECZAS_DNR), "USB") != NULL);

    /* Telemetry line format matches site/parser.js (including rot=) */
    char line[256];
    size_t len = ats_format_telemetry_line(line, sizeof(line), &ui, &tel);
    CHECK(len > 60u);
    CHECK(strstr(line, "ATS mode=eczas freq=224") != NULL);
    CHECK(strstr(line, "rot=180") != NULL);
    CHECK(strstr(line, "pct=") != NULL);
    CHECK(strstr(line, "wifi=1") != NULL);
    CHECK(strstr(line, "dnr=1") != NULL);
    CHECK(strstr(line, "view=eczas") != NULL);
    CHECK(strstr(line, "panel=ST7789") != NULL);

    ui.rotate_180 = false;
    len = ats_format_telemetry_line(line, sizeof(line), &ui, &tel);
    CHECK(len > 60u);
    CHECK(strstr(line, "rot=0") != NULL);

    /* H4: e-CzasPL mode without an active SSB patch reports the real 225 kHz AM tuning */
    tel.ssb_active = false;
    len = ats_format_telemetry_line(line, sizeof(line), &ui, &tel);
    CHECK(len > 60u);
    CHECK(strstr(line, "ATS mode=eczas freq=225 ") != NULL);
    CHECK(ats_ui_tuned_freq_khz(&ui, false) == 225u);
    CHECK(ats_ui_tuned_freq_khz(&ui, true) == 224u);
    ui.mode = ATS_MODE_LW_TUNE;
    ui.lw_freq_khz = 198u;
    CHECK(ats_ui_tuned_freq_khz(&ui, false) == 198u);
}

static void test_nvs_prefs_serialization_and_safety(void)
{
    ats_ui_state_t src;
    ats_ui_init(&src);
    src.mode = ATS_MODE_LW_TUNE;
    src.lw_freq_khz = 198u;
    src.bfo_hz = -140;
    src.volume = 32u;
    src.speaker_on = false;
    src.backlight_pct = 50u;
    src.rotate_180 = true;
    src.enc_half_step = true;
    /* Enable all optional runtime toggles in source — they MUST NOT be persisted! */
    src.wifi_on = true;
    src.dnr_on = true;
    src.usb_audio_on = true;

    ats_mini_prefs_t prefs;
    ats_prefs_from_ui(&src, &prefs);
    CHECK(prefs.magic == ATS_PREFS_MAGIC);
    CHECK(prefs.version == 2u);
    CHECK(prefs.version == ATS_PREFS_VERSION);

    /* Apply into fresh boot UI state */
    ats_ui_state_t dst;
    ats_ui_init(&dst);
    dst.dirty_radio = false;
    dst.dirty_backlight = false;
    dst.dirty_rotation = false;
    CHECK(ats_prefs_apply_to_ui(&prefs, &dst));
    CHECK(dst.mode == ATS_MODE_LW_TUNE);
    CHECK(dst.lw_freq_khz == 198u);
    CHECK(dst.bfo_hz == -140);
    CHECK(dst.volume == 32u);
    CHECK(dst.speaker_on == false);
    CHECK(dst.backlight_pct == 50u);
    CHECK(dst.rotate_180 == true);
    CHECK(dst.enc_half_step == true);
    CHECK(dst.dirty_radio && dst.dirty_backlight && dst.dirty_rotation);
    /* Explicit proof: optional toggles stay strictly OFF at boot! */
    CHECK(dst.wifi_on == false);
    CHECK(dst.dnr_on == false);
    CHECK(dst.usb_audio_on == false);

    /* Reject CRC corruption, bad magic, and old v1 version (H3 BFO sign migration!) */
    ats_mini_prefs_t bad = prefs;
    bad.crc32 ^= 0x00000001u;
    ats_ui_state_t untouched;
    ats_ui_init(&untouched);
    CHECK(!ats_prefs_apply_to_ui(&bad, &untouched));
    CHECK(untouched.volume == 45u && untouched.rotate_180 == false && untouched.bfo_hz == -11);

    bad = prefs;
    bad.magic = 0xDEADBEEFu;
    CHECK(!ats_prefs_apply_to_ui(&bad, &untouched));

    bad = prefs;
    bad.version = 1u; /* old v1 prefs with +11 Hz BFO must be rejected */
    bad.crc32 = si4732_crc32((const uint8_t *)&bad, offsetof(ats_mini_prefs_t, crc32));
    CHECK(!ats_prefs_apply_to_ui(&bad, &untouched));

    /* Valid CRC with out-of-range fields -> clamped safely */
    ats_mini_prefs_t oob;
    memset(&oob, 0, sizeof(oob));
    oob.magic = ATS_PREFS_MAGIC;
    oob.version = ATS_PREFS_VERSION;
    oob.mode = 99u;
    oob.lw_freq_khz = 500u;
    oob.bfo_hz = 25000;
    oob.volume = 200u;
    oob.speaker_on = 7u;
    oob.backlight_pct = 2u;
    oob.rotate_180 = 3u;
    oob.crc32 = si4732_crc32((const uint8_t *)&oob, offsetof(ats_mini_prefs_t, crc32));

    ats_ui_state_t clamped;
    ats_ui_init(&clamped);
    CHECK(ats_prefs_apply_to_ui(&oob, &clamped));
    CHECK(clamped.mode == ATS_MODE_JEDYNKA_AM);
    CHECK(clamped.lw_freq_khz == 279u);
    CHECK(clamped.bfo_hz == ATS_BFO_UI_MAX_HZ);
    CHECK(clamped.volume == SI4732_VOL_MAX);
    CHECK(clamped.speaker_on == true);
    CHECK(clamped.backlight_pct == 10u);
    CHECK(clamped.rotate_180 == true);
    CHECK(!clamped.wifi_on && !clamped.dnr_on && !clamped.usb_audio_on);

    /* Lower-bound clamping check */
    oob.lw_freq_khz = 10u;
    oob.bfo_hz = -25000;
    oob.backlight_pct = 250u;
    oob.crc32 = si4732_crc32((const uint8_t *)&oob, offsetof(ats_mini_prefs_t, crc32));
    CHECK(ats_prefs_apply_to_ui(&oob, &clamped));
    CHECK(clamped.lw_freq_khz == 153u);
    CHECK(clamped.bfo_hz == ATS_BFO_UI_MIN_HZ);
    CHECK(clamped.backlight_pct == 100u);
}

int main(void)
{
    test_si4732_builders_and_parsers();
    test_si4732_patch_validation_and_hex();
    test_polish_utf8_font();
    test_polish_weekday_sakamoto();
    test_encoder_hardware_and_screens();
    test_eczas_tab_and_menu_checkboxes();
    test_audio_decimator_and_dnr();
    test_strip_renderer_all_views_and_telemetry();
    test_nvs_prefs_serialization_and_safety();
    printf("test_ats_mini: ALL PASSED\n");
    return 0;
}
