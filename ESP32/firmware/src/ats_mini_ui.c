#include "ats_mini_ui.h"
#include "si4732_proto.h"
#include "usb_mode_proto.h"

#include <stdio.h>
#include <string.h>

/* Gray-code quadrature transition lookup table (Flash .rodata) */
static const int8_t QUAD_LUT[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
};

/* Polish weekday names (0=Niedziela .. 6=Sobota) in Flash .rodata */
static const char *const PL_WEEKDAYS[7] = {
    "Niedziela",
    "Poniedziałek",
    "Wtorek",
    "Środa",
    "Czwartek",
    "Piątek",
    "Sobota"
};

/* Top-level Polish MENU PROJEKTU item labels in Flash .rodata */
static const char *const PL_MENU_LABELS[ATS_MENU_COUNT] = {
    "Zakładka e-CzasPL",
    "Tryb pracy",
    "Serwer HTTP + Wi-Fi",
    "Filtr szumów USB",
    "Tryb USB",
    "Głośnik wewnętrzny",
    "Głośność",
    "Strojenie BFO",
    "Częstotliwość LW",
    "Jasność ekranu",
    "Obrót ekranu",
    "Enkoder",
    "Tryb wgrywania (BOOT)",
    "Powrót"
};

/* Dedicated e-CzasPL tab items (checkboxes + quick views) in Flash .rodata */
static const char *const PL_ECZAS_TAB_LABELS[ATS_ECZAS_TAB_COUNT] = {
    "Serwer HTTP + Wi-Fi",
    "Odszumianie (USB/PCM)",
    "Tryb USB",
    "Głośnik wewnętrzny",
    "Widok Zegara Atomowego",
    "Strojenie Anteny 225 kHz",
    "Powrót do Menu"
};

/* ===================== Rotary Encoder State Machine ===================== */

void ats_encoder_init(ats_encoder_t *enc, bool a_high, bool b_high, bool btn_pressed)
{
    if (enc == NULL) {
        return;
    }
    memset(enc, 0, sizeof(*enc));
    enc->prev_ab = (uint8_t)((a_high ? 2u : 0u) | (b_high ? 1u : 0u));
    enc->btn_raw_prev = btn_pressed;
    enc->btn_stable = btn_pressed;
}

int8_t ats_encoder_update_quad(ats_encoder_t *enc, bool a_high, bool b_high)
{
    if (enc == NULL) {
        return 0;
    }
    uint8_t cur = (uint8_t)((a_high ? 2u : 0u) | (b_high ? 1u : 0u));
    uint8_t idx = (uint8_t)((enc->prev_ab << 2) | cur);
    enc->prev_ab = cur;
    int8_t step = QUAD_LUT[idx];
    int8_t thresh = enc->half_step ? 2 : 4;
    if (step == 0) {
        if (cur == 3u) {
            enc->accum = 0;
        }
        return 0;
    }
    enc->accum = (int8_t)(enc->accum + step);
    if (enc->accum >= thresh) {
        enc->accum = 0;
        return 1;
    }
    if (enc->accum <= -thresh) {
        enc->accum = 0;
        return -1;
    }
    /* Rest-state (AB=11) resync prevents partial contact bounce from drifting detent phase */
    if (cur == 3u) {
        enc->accum = 0;
    }
    return 0;
}

ats_btn_event_t ats_encoder_update_btn(ats_encoder_t *enc, bool btn_pressed, uint32_t now_ms)
{
    if (enc == NULL) {
        return ATS_BTN_NONE;
    }
    if (btn_pressed != enc->btn_raw_prev) {
        enc->btn_raw_prev = btn_pressed;
        enc->btn_debounce_ms = now_ms;
    }
    if ((uint32_t)(now_ms - enc->btn_debounce_ms) >= ATS_ENC_DEBOUNCE_MS) {
        if (btn_pressed != enc->btn_stable) {
            enc->btn_stable = btn_pressed;
            if (btn_pressed) {
                enc->btn_press_start_ms = now_ms;
                enc->long_fired = false;
            } else if (!enc->long_fired) {
                return ATS_BTN_SHORT;
            }
        }
    }
    if (enc->btn_stable && !enc->long_fired &&
        (uint32_t)(now_ms - enc->btn_press_start_ms) >= ATS_ENC_LONG_PRESS_MS) {
        enc->long_fired = true;
        return ATS_BTN_LONG;
    }
    return ATS_BTN_NONE;
}

/* ===================== UI State Machine ===================== */

static void clamp_scroll(uint8_t cursor, uint8_t *scroll, uint8_t visible, uint8_t total)
{
    if (cursor < *scroll) {
        *scroll = cursor;
    } else if (cursor >= (uint8_t)(*scroll + visible)) {
        *scroll = (uint8_t)(cursor - visible + 1u);
    }
    uint8_t max_sc = (total > visible) ? (uint8_t)(total - visible) : 0u;
    if (*scroll > max_sc) {
        *scroll = max_sc;
    }
}

void ats_ui_init(ats_ui_state_t *ui)
{
    if (ui == NULL) {
        return;
    }
    memset(ui, 0, sizeof(*ui));
    ui->mode = ATS_MODE_JEDYNKA_AM;
    ui->view = ATS_VIEW_CLOCK;
    ui->prev_view = ATS_VIEW_CLOCK;
    ui->lw_freq_khz = SI4732_ECZAS_AM_KHZ;
    ui->bfo_hz = SI4732_ECZAS_BFO_DEFAULT;
    ui->volume = 45u;
    ui->speaker_on = true;
    ui->backlight_pct = 80u;
    ui->rotate_180 = false;
    /* All optional toggles strictly OFF (WYŁ) by default at boot */
    ui->wifi_on = false;
    ui->dnr_on = false;
    ui->usb_audio_on = false;
    ui->usb_mode = (uint8_t)USB_MODE_DEFAULT;
    ui->usb_mode_sel = (uint8_t)USB_MODE_DEFAULT;
    ui->dirty_radio = true;
    ui->dirty_backlight = true;
    ui->dirty_rotation = true;
    ui->pending_actions = (uint32_t)(ATS_ACT_RADIO_APPLY | ATS_ACT_BACKLIGHT_APPLY | ATS_ACT_ROTATION_APPLY);
}

static uint32_t adjust_volume(ats_ui_state_t *ui, int8_t delta)
{
    int v = (int)ui->volume + (int)delta * 2;
    if (v < 0) v = 0;
    if (v > (int)SI4732_VOL_MAX) v = (int)SI4732_VOL_MAX;
    ui->volume = (uint8_t)v;
    ui->dirty_radio = true;
    return (uint32_t)ATS_ACT_RADIO_APPLY;
}

static uint32_t adjust_bfo(ats_ui_state_t *ui, int8_t delta, int16_t min_hz, int16_t max_hz)
{
    int b = (int)ui->bfo_hz + (int)delta * ATS_BFO_UI_STEP_HZ;
    if (b < (int)min_hz) b = (int)min_hz;
    if (b > (int)max_hz) b = (int)max_hz;
    ui->bfo_hz = (int16_t)b;
    ui->dirty_radio = true;
    return (uint32_t)ATS_ACT_RADIO_APPLY;
}

static uint32_t adjust_lw_freq(ats_ui_state_t *ui, int8_t delta)
{
    int f = (int)ui->lw_freq_khz + (int)delta;
    if (f < 153) f = 153;
    if (f > 279) f = 279;
    ui->lw_freq_khz = (uint16_t)f;
    ui->dirty_radio = true;
    return (uint32_t)ATS_ACT_RADIO_APPLY;
}

static uint32_t adjust_backlight(ats_ui_state_t *ui, int8_t delta)
{
    int bl = (int)ui->backlight_pct + (int)delta * 10;
    if (bl < 10) bl = 10;
    if (bl > 100) bl = 100;
    ui->backlight_pct = (uint8_t)bl;
    ui->dirty_backlight = true;
    return (uint32_t)ATS_ACT_BACKLIGHT_APPLY;
}

uint32_t ats_ui_on_rotate(ats_ui_state_t *ui, int8_t delta)
{
    uint32_t act = (uint32_t)ATS_ACT_NONE;
    if (ui == NULL || delta == 0) {
        return act;
    }

    if (ui->view == ATS_VIEW_ECZAS_TAB && ui->eczas_editing) {
        ui->usb_mode_sel = (uint8_t)usb_mode_next((eczas_usb_mode_t)ui->usb_mode_sel, delta > 0 ? 1 : -1);
    } else if (ui->view == ATS_VIEW_ECZAS_TAB) {
        int next = (int)ui->eczas_cursor + (delta > 0 ? 1 : -1);
        if (next < 0) next = 0;
        if (next >= ATS_ECZAS_TAB_COUNT) next = ATS_ECZAS_TAB_COUNT - 1;
        ui->eczas_cursor = (uint8_t)next;
        clamp_scroll(ui->eczas_cursor, &ui->eczas_scroll, ATS_ECZAS_VISIBLE_ROWS, ATS_ECZAS_TAB_COUNT);
    } else if (ui->view == ATS_VIEW_MENU) {
        if (!ui->menu_editing) {
            int next = (int)ui->menu_cursor + (delta > 0 ? 1 : -1);
            if (next < 0) next = 0;
            if (next >= ATS_MENU_COUNT) next = ATS_MENU_COUNT - 1;
            ui->menu_cursor = (uint8_t)next;
            clamp_scroll(ui->menu_cursor, &ui->menu_scroll, ATS_MENU_VISIBLE_ROWS, ATS_MENU_COUNT);
        } else {
            switch ((ats_menu_item_t)ui->menu_cursor) {
                case ATS_MENU_VOLUME:    act = adjust_volume(ui, delta); break;
                case ATS_MENU_BFO:       act = adjust_bfo(ui, delta, ATS_BFO_UI_MIN_HZ, ATS_BFO_UI_MAX_HZ); break;
                case ATS_MENU_LW_FREQ:   act = adjust_lw_freq(ui, delta); break;
                case ATS_MENU_BACKLIGHT: act = adjust_backlight(ui, delta); break;
                case ATS_MENU_USB_MODE:
                    ui->usb_mode_sel = (uint8_t)usb_mode_next((eczas_usb_mode_t)ui->usb_mode_sel,
                                                              delta > 0 ? 1 : -1);
                    break;
                default: break;
            }
        }
    } else if (ui->view == ATS_VIEW_ANTENNA) {
        act = (ui->mode == ATS_MODE_LW_TUNE)
                  ? adjust_lw_freq(ui, delta)
                  : adjust_bfo(ui, delta, ATS_BFO_ANT_MIN_HZ, ATS_BFO_ANT_MAX_HZ);
    } else {
        /* Screens 1 (Clock) & 2 (Jedynka AM): rotate adjusts volume directly */
        act = adjust_volume(ui, delta);
    }

    ui->pending_actions |= act;
    return act;
}

/* First click starts the Tryb USB selection, the second one confirms it. A
 * changed mode is applied by the board (NVS + esp_restart -> new USB PID). */
static uint32_t usb_mode_click(ats_ui_state_t *ui, bool *editing)
{
    if (!*editing) {
        *editing = true;
        ui->usb_mode_sel = (uint8_t)usb_mode_sanitize((int)ui->usb_mode);
        return (uint32_t)ATS_ACT_NONE;
    }
    *editing = false;
    ui->usb_mode_sel = (uint8_t)usb_mode_sanitize((int)ui->usb_mode_sel);
    if (ui->usb_mode_sel == ui->usb_mode) {
        return (uint32_t)ATS_ACT_NONE;
    }
    ui->usb_mode = ui->usb_mode_sel;
    return (uint32_t)ATS_ACT_USB_MODE_APPLY;
}

static uint32_t handle_eczas_tab_click(ats_ui_state_t *ui)
{
    switch ((ats_eczas_tab_item_t)ui->eczas_cursor) {
        case ATS_ECZAS_HTTP_WIFI:
            ui->wifi_on = !ui->wifi_on;
            return (uint32_t)ATS_ACT_WIFI_TOGGLE;
        case ATS_ECZAS_DNR:
            ui->dnr_on = !ui->dnr_on;
            return (uint32_t)ATS_ACT_DNR_TOGGLE;
        case ATS_ECZAS_USB_MODE:
            return usb_mode_click(ui, &ui->eczas_editing);
        case ATS_ECZAS_SPEAKER:
            ui->speaker_on = !ui->speaker_on;
            ui->dirty_radio = true;
            return (uint32_t)(ATS_ACT_RADIO_APPLY | ATS_ACT_SPEAKER_TOGGLE);
        case ATS_ECZAS_OPEN_CLOCK:
            ui->view = ATS_VIEW_CLOCK;
            ui->prev_view = ATS_VIEW_CLOCK;
            return (uint32_t)ATS_ACT_NONE;
        case ATS_ECZAS_OPEN_ANTENNA:
            ui->view = ATS_VIEW_ANTENNA;
            ui->prev_view = ATS_VIEW_ANTENNA;
            return (uint32_t)ATS_ACT_NONE;
        case ATS_ECZAS_BACK:
        default:
            ui->view = ATS_VIEW_MENU;
            return (uint32_t)ATS_ACT_NONE;
    }
}

static uint32_t handle_menu_click(ats_ui_state_t *ui)
{
    switch ((ats_menu_item_t)ui->menu_cursor) {
        case ATS_MENU_ECZAS_TAB:
            ui->view = ATS_VIEW_ECZAS_TAB;
            clamp_scroll(ui->eczas_cursor, &ui->eczas_scroll, ATS_ECZAS_VISIBLE_ROWS, ATS_ECZAS_TAB_COUNT);
            return (uint32_t)ATS_ACT_NONE;
        case ATS_MENU_MODE:
            ui->mode = (ats_radio_mode_t)(((int)ui->mode + 1) % ATS_MODE_COUNT);
            /* H2: Default speaker OFF when entering e-CzasPL mode to keep RF quiet */
            if (ui->mode == ATS_MODE_ECZAS_SSB) {
                ui->speaker_on = false;
            }
            ui->dirty_radio = true;
            return (uint32_t)(ATS_ACT_RADIO_APPLY | ATS_ACT_MODE_CHANGED);
        case ATS_MENU_WIFI:
            ui->wifi_on = !ui->wifi_on;
            return (uint32_t)ATS_ACT_WIFI_TOGGLE;
        case ATS_MENU_DNR:
            ui->dnr_on = !ui->dnr_on;
            return (uint32_t)ATS_ACT_DNR_TOGGLE;
        case ATS_MENU_USB_MODE:
            return usb_mode_click(ui, &ui->menu_editing);
        case ATS_MENU_SPEAKER:
            ui->speaker_on = !ui->speaker_on;
            ui->dirty_radio = true;
            return (uint32_t)(ATS_ACT_RADIO_APPLY | ATS_ACT_SPEAKER_TOGGLE);
        case ATS_MENU_VOLUME:
        case ATS_MENU_BFO:
        case ATS_MENU_LW_FREQ:
        case ATS_MENU_BACKLIGHT:
            ui->menu_editing = !ui->menu_editing;
            return (uint32_t)ATS_ACT_NONE;
        case ATS_MENU_ROTATION:
            ui->rotate_180 = !ui->rotate_180;
            ui->dirty_rotation = true;
            return (uint32_t)ATS_ACT_ROTATION_APPLY;
        case ATS_MENU_ENCODER:
            ui->enc_half_step = !ui->enc_half_step;
            return (uint32_t)ATS_ACT_ENCODER_APPLY;
        case ATS_MENU_BOOTLOADER:
            return (uint32_t)ATS_ACT_BOOTLOADER;
        case ATS_MENU_BACK:
        default:
            ui->menu_editing = false;
            ui->view = (ui->prev_view < ATS_VIEW_LIVE_COUNT) ? ui->prev_view : ATS_VIEW_CLOCK;
            return (uint32_t)ATS_ACT_NONE;
    }
}

uint32_t ats_ui_on_button(ats_ui_state_t *ui, ats_btn_event_t ev)
{
    uint32_t act = (uint32_t)ATS_ACT_NONE;
    if (ui == NULL || ev == ATS_BTN_NONE) {
        return act;
    }

    if (ui->view == ATS_VIEW_ECZAS_TAB) {
        if (ev == ATS_BTN_LONG) {
            ui->eczas_editing = false;
            ui->view = ATS_VIEW_MENU;
            return act;
        }
        act = handle_eczas_tab_click(ui);
        ui->pending_actions |= act;
        return act;
    }

    if (ui->view == ATS_VIEW_MENU) {
        if (ev == ATS_BTN_LONG) {
            ui->menu_editing = false;
            ui->view = (ui->prev_view < ATS_VIEW_LIVE_COUNT) ? ui->prev_view : ATS_VIEW_CLOCK;
            return act;
        }
        act = handle_menu_click(ui);
        ui->pending_actions |= act;
        return act;
    }

    /* Live screens 1..3: Short click opens MENU PROJEKTU; Long press cycles live screens */
    if (ev == ATS_BTN_SHORT) {
        ui->prev_view = ui->view;
        ui->view = ATS_VIEW_MENU;
        ui->menu_editing = false;
        clamp_scroll(ui->menu_cursor, &ui->menu_scroll, ATS_MENU_VISIBLE_ROWS, ATS_MENU_COUNT);
    } else if (ev == ATS_BTN_LONG) {
        ui->view = (ats_screen_view_t)(((int)ui->view + 1) % ATS_VIEW_LIVE_COUNT);
        ui->prev_view = ui->view;
    }
    return act;
}

uint32_t ats_ui_take_actions(ats_ui_state_t *ui)
{
    if (ui == NULL) {
        return (uint32_t)ATS_ACT_NONE;
    }
    uint32_t acts = ui->pending_actions;
    ui->pending_actions = (uint32_t)ATS_ACT_NONE;
    return acts;
}

/* ===================== NVS Preferences Serialization ===================== */

_Static_assert(offsetof(ats_mini_prefs_t, crc32) == 16u, "ats_mini_prefs_t crc32 offset");
_Static_assert(sizeof(ats_mini_prefs_t) == 20u, "ats_mini_prefs_t size");

static uint16_t clamp_lw_freq(uint16_t f)
{
    if (f < 153u) return 153u;
    if (f > 279u) return 279u;
    return f;
}

static int16_t clamp_bfo_hz(int16_t b)
{
    if (b < ATS_BFO_UI_MIN_HZ) return (int16_t)ATS_BFO_UI_MIN_HZ;
    if (b > ATS_BFO_UI_MAX_HZ) return (int16_t)ATS_BFO_UI_MAX_HZ;
    return b;
}

static uint8_t clamp_backlight_pct(uint8_t bl)
{
    if (bl < 10u) return 10u;
    if (bl > 100u) return 100u;
    return bl;
}

void ats_prefs_from_ui(const ats_ui_state_t *ui, ats_mini_prefs_t *out)
{
    if (ui == NULL || out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->magic = ATS_PREFS_MAGIC;
    out->version = ATS_PREFS_VERSION;
    out->mode = ((unsigned)ui->mode < (unsigned)ATS_MODE_COUNT)
                    ? (uint8_t)ui->mode
                    : (uint8_t)ATS_MODE_JEDYNKA_AM;
    out->lw_freq_khz = clamp_lw_freq(ui->lw_freq_khz);
    out->bfo_hz = clamp_bfo_hz(ui->bfo_hz);
    out->volume = (ui->volume > SI4732_VOL_MAX) ? (uint8_t)SI4732_VOL_MAX : ui->volume;
    out->speaker_on = ui->speaker_on ? 1u : 0u;
    out->backlight_pct = clamp_backlight_pct(ui->backlight_pct);
    out->rotate_180 = ui->rotate_180 ? 1u : 0u;
    out->enc_half_step = ui->enc_half_step ? 1u : 0u;
    out->crc32 = si4732_crc32((const uint8_t *)out, offsetof(ats_mini_prefs_t, crc32));
}

bool ats_prefs_apply_to_ui(const ats_mini_prefs_t *prefs, ats_ui_state_t *ui)
{
    if (prefs == NULL || ui == NULL) {
        return false;
    }
    if (prefs->magic != ATS_PREFS_MAGIC || prefs->version != ATS_PREFS_VERSION) {
        return false;
    }
    uint32_t calc = si4732_crc32((const uint8_t *)prefs, offsetof(ats_mini_prefs_t, crc32));
    if (calc != prefs->crc32) {
        return false;
    }
    ui->mode = (prefs->mode < (uint8_t)ATS_MODE_COUNT)
                   ? (ats_radio_mode_t)prefs->mode
                   : ATS_MODE_JEDYNKA_AM;
    ui->lw_freq_khz = clamp_lw_freq(prefs->lw_freq_khz);
    ui->bfo_hz = clamp_bfo_hz(prefs->bfo_hz);
    ui->volume = (prefs->volume > SI4732_VOL_MAX) ? (uint8_t)SI4732_VOL_MAX : prefs->volume;
    ui->speaker_on = (prefs->speaker_on != 0u);
    ui->backlight_pct = clamp_backlight_pct(prefs->backlight_pct);
    ui->rotate_180 = (prefs->rotate_180 != 0u);
    ui->enc_half_step = (prefs->enc_half_step != 0u);
    /* Intentionally NEVER touches ui->wifi_on, ui->dnr_on, or ui->usb_audio_on */
    ui->dirty_radio = true;
    ui->dirty_backlight = true;
    ui->dirty_rotation = true;
    return true;
}

/* ===================== Helpers, Weekday & Telemetry ===================== */

uint16_t ats_ui_effective_freq_khz(const ats_ui_state_t *ui)
{
    if (ui == NULL) {
        return SI4732_ECZAS_AM_KHZ;
    }
    if (ui->mode == ATS_MODE_ECZAS_SSB) {
        return SI4732_ECZAS_SSB_KHZ;
    }
    if (ui->mode == ATS_MODE_JEDYNKA_AM) {
        return SI4732_ECZAS_AM_KHZ;
    }
    return ui->lw_freq_khz;
}

uint16_t ats_ui_tuned_freq_khz(const ats_ui_state_t *ui, bool ssb_active)
{
    if (ui != NULL && ui->mode == ATS_MODE_ECZAS_SSB && !ssb_active) {
        return SI4732_ECZAS_AM_KHZ;
    }
    return ats_ui_effective_freq_khz(ui);
}

const char *ats_mode_name(ats_radio_mode_t mode)
{
    switch (mode) {
        case ATS_MODE_ECZAS_SSB:  return "eczas";
        case ATS_MODE_JEDYNKA_AM: return "am";
        case ATS_MODE_LW_TUNE:    return "lw";
        default:                  return "am";
    }
}

const char *ats_mode_label_pl(ats_radio_mode_t mode)
{
    switch (mode) {
        case ATS_MODE_ECZAS_SSB:  return "e-CzasPL 225";
        case ATS_MODE_JEDYNKA_AM: return "Jedynka AM";
        case ATS_MODE_LW_TUNE:    return "Fale Długie";
        default:                  return "Jedynka AM";
    }
}

const char *ats_view_name(ats_screen_view_t view)
{
    switch (view) {
        case ATS_VIEW_CLOCK:     return "clock";
        case ATS_VIEW_RADIO:     return "radio";
        case ATS_VIEW_ANTENNA:   return "antenna";
        case ATS_VIEW_MENU:      return "menu";
        case ATS_VIEW_ECZAS_TAB: return "eczas";
        default:                 return "clock";
    }
}

const char *ats_menu_item_label_pl(ats_menu_item_t item)
{
    if ((int)item < 0 || item >= ATS_MENU_COUNT) {
        return "";
    }
    return PL_MENU_LABELS[item];
}

const char *ats_eczas_tab_label_pl(ats_eczas_tab_item_t item)
{
    if ((int)item < 0 || item >= ATS_ECZAS_TAB_COUNT) {
        return "";
    }
    return PL_ECZAS_TAB_LABELS[item];
}

uint8_t ats_weekday_from_ymd(uint16_t year, uint8_t month, uint8_t day)
{
    static const uint8_t t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (month < 1u || month > 12u || day < 1u || day > 31u) {
        return 0u;
    }
    int y = (int)year;
    if (month < 3u) {
        y -= 1;
    }
    int w = (y + y / 4 - y / 100 + y / 400 + (int)t[month - 1u] + (int)day) % 7;
    if (w < 0) {
        w += 7;
    }
    return (uint8_t)w;
}

const char *ats_polish_weekday(uint16_t year, uint8_t month, uint8_t day)
{
    return PL_WEEKDAYS[ats_weekday_from_ymd(year, month, day)];
}

uint8_t ats_battery_mv_to_pct(uint16_t vbat_mv)
{
    static const uint16_t mv_tbl[6]  = {3200u, 3550u, 3720u, 3860u, 4020u, 4180u};
    static const uint8_t  pct_tbl[6] = {   0u,   15u,   40u,   65u,   85u,  100u};
    if (vbat_mv <= mv_tbl[0]) {
        return 0u;
    }
    if (vbat_mv >= mv_tbl[5]) {
        return 100u;
    }
    for (int i = 0; i < 5; ++i) {
        if (vbat_mv <= mv_tbl[i + 1]) {
            uint32_t span_mv = (uint32_t)(mv_tbl[i + 1] - mv_tbl[i]);
            uint32_t span_pct = (uint32_t)(pct_tbl[i + 1] - pct_tbl[i]);
            uint32_t delta = (uint32_t)(vbat_mv - mv_tbl[i]);
            return (uint8_t)(pct_tbl[i] + (delta * span_pct) / span_mv);
        }
    }
    return 100u;
}

void ats_audio_decim_init(ats_audio_decim_t *st)
{
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    st->dnr_env = 512;
}

int16_t ats_audio_process_8k_sample(ats_audio_decim_t *st, int16_t raw_adc, bool dnr_on)
{
    if (st == NULL) return 0;
    int32_t avg = (int32_t)raw_adc;
    st->dc_q8 += ((avg << 8) - st->dc_q8) >> 6;
    int32_t ac = (avg - (st->dc_q8 >> 8)) * 12;
    if (dnr_on) {
        int32_t mag = ac < 0 ? -ac : ac;
        int32_t lim = st->dnr_env * 3;
        if (lim < 1200) lim = 1200;
        if (mag > lim) ac = (ac > 0) ? lim : -lim;
        st->dnr_env += (mag - st->dnr_env) >> 5;
    }
    if (ac > 32767) ac = 32767;
    if (ac < -32768) ac = -32768;
    return (int16_t)ac;
}

bool ats_audio_decim_push(ats_audio_decim_t *st, int16_t raw_adc, bool dnr_on, int16_t *pcm_out)
{
    if (st == NULL || pcm_out == NULL) return false;
    st->acc += (int32_t)raw_adc;
    if (++st->count < 5u) return false;
    int32_t avg = st->acc / 5;
    st->acc = 0;
    st->count = 0u;
    *pcm_out = ats_audio_process_8k_sample(st, (int16_t)avg, dnr_on);
    return true;
}

size_t ats_format_telemetry_line(char *out,
                                 size_t out_cap,
                                 const ats_ui_state_t *ui,
                                 const ats_ui_telemetry_t *tel)
{
    if (out == NULL || out_cap == 0u || ui == NULL || tel == NULL) {
        return 0u;
    }
    int n = snprintf(
        out, out_cap,
        "ATS mode=%s freq=%u bfo=%d rssi=%u snr=%u vol=%u spk=%d bl=%u rot=%u "
        "vbat=%u pct=%u usb=%d adc=%u si4732=%d patch=%d wifi_pause=%d "
        "wifi=%d dnr=%d aud=%d view=%s panel=%s sync_win=%d sync_rem=%u usb_mode=%s",
        ats_mode_name(ui->mode),
        (unsigned)ats_ui_tuned_freq_khz(ui, tel->ssb_active),
        (int)ui->bfo_hz,
        (unsigned)tel->rssi_dbuv,
        (unsigned)tel->snr_db,
        (unsigned)ui->volume,
        ui->speaker_on ? 1 : 0,
        (unsigned)ui->backlight_pct,
        ui->rotate_180 ? 180u : 0u,
        (unsigned)tel->vbat_mv,
        (unsigned)ats_battery_mv_to_pct(tel->vbat_mv),
        tel->usb_power ? 1 : 0,
        (unsigned)tel->adc_rms_pct,
        tel->si4732_ok ? 1 : 0,
        tel->patch_loaded ? 1 : 0,
        tel->wifi_paused_adc ? 1 : 0,
        ui->wifi_on ? 1 : 0,
        ui->dnr_on ? 1 : 0,
        ui->usb_audio_on ? 1 : 0,
        ats_view_name(ui->view),
        tel->panel_name[0] ? tel->panel_name : "NONE",
        tel->wifi_sync_window ? 1 : 0,
        (unsigned)tel->wifi_sync_rem_s,
        usb_mode_token((eczas_usb_mode_t)ui->usb_mode)
    );
    if (n < 0) {
        out[0] = '\0';
        return 0u;
    }
    return (size_t)n < out_cap ? (size_t)n : (out_cap - 1u);
}

void ats_sync_sched_init(ats_sync_sched_t *s)
{
    if (s != NULL) {
        memset(s, 0, sizeof(*s));
    }
}

static bool sync_mono_before(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) < 0;
}

static uint32_t sync_secs_to_hour(const ats_sync_input_t *in)
{
    uint32_t m = in->minute > 59u ? 59u : in->minute;
    uint32_t sec = in->second > 59u ? 59u : in->second;
    return (60u - m) * 60u - sec;
}

static ats_sync_event_t sync_leave(ats_sync_sched_t *s, uint32_t mono_s, ats_sync_event_t ev)
{
    /* A fix at e.g. 14:58:20 must not reopen the same 14:57 slot. */
    s->slot_done_until_s = s->by_clock ? s->slot_end_mono_s : mono_s;
    s->active = false;
    s->rem_s = 0u;
    s->run_since_mono_s = mono_s;
    return ev;
}

void ats_sync_sched_abort(ats_sync_sched_t *s, uint32_t mono_s)
{
    if (s == NULL) {
        return;
    }
    if (s->active) {
        (void)sync_leave(s, mono_s, ATS_SYNC_EV_NONE);
    }
    s->run_since_mono_s = mono_s;
}

ats_sync_event_t ats_sync_sched_step(ats_sync_sched_t *s, const ats_sync_input_t *in)
{
    if (s == NULL || in == NULL) {
        return ATS_SYNC_EV_NONE;
    }
    if (!in->wifi_user_on) {
        bool was_active = s->active;
        s->active = false;
        s->rem_s = 0u;
        s->prev_user_on = false;
        return was_active ? ATS_SYNC_EV_CANCEL : ATS_SYNC_EV_NONE;
    }

    bool in_slot = in->has_time && in->minute >= ATS_SYNC_WIN_START_MIN && in->minute <= 59u;
    if (!s->prev_user_on) {
        s->prev_user_on = true;
        s->run_since_mono_s = in->mono_s;
        /* Wi-Fi switched on inside the slot right after a verified fix: keep Wi-Fi, wait for next hour. */
        s->slot_done_until_s = (in_slot && in->fix_age_s < ATS_SYNC_FRESH_FIX_S)
                                   ? in->mono_s + sync_secs_to_hour(in) : in->mono_s;
    }

    if (s->active) {
        if (in->fix_seq != 0u && in->fix_seq != s->seq_at_start) {
            return sync_leave(s, in->mono_s, ATS_SYNC_EV_EXIT_FIX);
        }
        uint32_t elapsed = in->mono_s - s->start_mono_s;
        uint32_t rem = elapsed >= s->budget_s ? 0u : (uint32_t)s->budget_s - elapsed;
        if (s->by_clock && in->has_time) {
            uint32_t to_hour = in_slot ? sync_secs_to_hour(in) : 0u;
            if (to_hour < rem) {
                rem = to_hour;
            }
        }
        s->rem_s = (uint16_t)rem;
        if (rem == 0u) {
            return sync_leave(s, in->mono_s, ATS_SYNC_EV_EXIT_TIMEOUT);
        }
        return ATS_SYNC_EV_NONE;
    }

    uint32_t budget;
    if (in_slot && !sync_mono_before(in->mono_s, s->slot_done_until_s)) {
        uint32_t to_hour = sync_secs_to_hour(in);
        if (to_hour < ATS_SYNC_MIN_ENTRY_S) {
            s->slot_done_until_s = in->mono_s + to_hour;
            return ATS_SYNC_EV_NONE;
        }
        budget = to_hour > ATS_SYNC_WIN_DUR_S ? ATS_SYNC_WIN_DUR_S : to_hour;
        s->by_clock = true;
        s->slot_end_mono_s = in->mono_s + to_hour;
    } else if (!in->has_time && (in->mono_s - s->run_since_mono_s) >= ATS_SYNC_UNSYNCED_RUN_S) {
        budget = ATS_SYNC_WIN_DUR_S;
        s->by_clock = false;
        s->slot_end_mono_s = in->mono_s + budget;
    } else {
        return ATS_SYNC_EV_NONE;
    }
    s->active = true;
    s->budget_s = (uint16_t)budget;
    s->rem_s = (uint16_t)budget;
    s->start_mono_s = in->mono_s;
    s->seq_at_start = in->fix_seq;
    return ATS_SYNC_EV_ENTER;
}
