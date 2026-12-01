#include "ats_mini_ui.h"
#include "si4732_proto.h"

#include <stdio.h>
#include <string.h>

/* RGB565 helper (5-6-5) */
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | (((b) & 0xF8u) >> 3)))

#define COL_BG         RGB565(11, 17, 32)
#define COL_HDR        RGB565(15, 29, 54)
#define COL_CARD       RGB565(19, 32, 56)
#define COL_BORDER     RGB565(45, 72, 112)
#define COL_TEXT       RGB565(242, 246, 252)
#define COL_MUTED      RGB565(148, 163, 184)
#define COL_CYAN       RGB565(56, 189, 248)
#define COL_GREEN      RGB565(34, 197, 94)
#define COL_AMBER      RGB565(251, 191, 36)
#define COL_RED        RGB565(239, 68, 68)
#define COL_DARK_BAR   RGB565(30, 41, 59)

/* Minimal crisp 5x7 uppercase + digit + punctuation bitmap font (ASCII 32..95).
 * Lowercase letters fold cleanly to uppercase or compact 5x7 glyphs to keep ROM tiny. */
static const uint8_t FONT5X7[64][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, /* 32 ' ' */
    {0x00, 0x00, 0x5F, 0x00, 0x00}, /* 33 '!' */
    {0x00, 0x07, 0x00, 0x07, 0x00}, /* 34 '"' */
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, /* 35 '#' */
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, /* 36 '$' */
    {0x23, 0x13, 0x08, 0x64, 0x62}, /* 37 '%' */
    {0x36, 0x49, 0x55, 0x22, 0x50}, /* 38 '&' */
    {0x00, 0x05, 0x03, 0x00, 0x00}, /* 39 ''' */
    {0x00, 0x1C, 0x22, 0x41, 0x00}, /* 40 '(' */
    {0x00, 0x41, 0x22, 0x1C, 0x00}, /* 41 ')' */
    {0x14, 0x08, 0x3E, 0x08, 0x14}, /* 42 '*' */
    {0x08, 0x08, 0x3E, 0x08, 0x08}, /* 43 '+' */
    {0x00, 0x50, 0x30, 0x00, 0x00}, /* 44 ',' */
    {0x08, 0x08, 0x08, 0x08, 0x08}, /* 45 '-' */
    {0x00, 0x60, 0x60, 0x00, 0x00}, /* 46 '.' */
    {0x20, 0x10, 0x08, 0x04, 0x02}, /* 47 '/' */
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* 48 '0' */
    {0x00, 0x42, 0x7F, 0x40, 0x00}, /* 49 '1' */
    {0x42, 0x61, 0x51, 0x49, 0x46}, /* 50 '2' */
    {0x21, 0x41, 0x45, 0x4B, 0x31}, /* 51 '3' */
    {0x18, 0x14, 0x12, 0x7F, 0x10}, /* 52 '4' */
    {0x27, 0x45, 0x45, 0x45, 0x39}, /* 53 '5' */
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* 54 '6' */
    {0x01, 0x71, 0x09, 0x05, 0x03}, /* 55 '7' */
    {0x36, 0x49, 0x49, 0x49, 0x36}, /* 56 '8' */
    {0x06, 0x49, 0x49, 0x29, 0x1E}, /* 57 '9' */
    {0x00, 0x36, 0x36, 0x00, 0x00}, /* 58 ':' */
    {0x00, 0x56, 0x36, 0x00, 0x00}, /* 59 ';' */
    {0x08, 0x14, 0x22, 0x41, 0x00}, /* 60 '<' */
    {0x14, 0x14, 0x14, 0x14, 0x14}, /* 61 '=' */
    {0x00, 0x41, 0x22, 0x14, 0x08}, /* 62 '>' */
    {0x02, 0x01, 0x51, 0x09, 0x06}, /* 63 '?' */
    {0x32, 0x49, 0x79, 0x41, 0x3E}, /* 64 '@' */
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* 65 'A' */
    {0x7F, 0x49, 0x49, 0x49, 0x36}, /* 66 'B' */
    {0x3E, 0x41, 0x41, 0x41, 0x22}, /* 67 'C' */
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* 68 'D' */
    {0x7F, 0x49, 0x49, 0x49, 0x41}, /* 69 'E' */
    {0x7F, 0x09, 0x09, 0x09, 0x01}, /* 70 'F' */
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* 71 'G' */
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* 72 'H' */
    {0x00, 0x41, 0x7F, 0x41, 0x00}, /* 73 'I' */
    {0x20, 0x40, 0x41, 0x3F, 0x01}, /* 74 'J' */
    {0x7F, 0x08, 0x14, 0x22, 0x41}, /* 75 'K' */
    {0x7F, 0x40, 0x40, 0x40, 0x40}, /* 76 'L' */
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* 77 'M' */
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* 78 'N' */
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* 79 'O' */
    {0x7F, 0x09, 0x09, 0x09, 0x06}, /* 80 'P' */
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* 81 'Q' */
    {0x7F, 0x09, 0x19, 0x29, 0x46}, /* 82 'R' */
    {0x46, 0x49, 0x49, 0x49, 0x31}, /* 83 'S' */
    {0x01, 0x01, 0x7F, 0x01, 0x01}, /* 84 'T' */
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* 85 'U' */
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* 86 'V' */
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* 87 'W' */
    {0x63, 0x14, 0x08, 0x14, 0x63}, /* 88 'X' */
    {0x07, 0x08, 0x70, 0x08, 0x07}, /* 89 'Y' */
    {0x61, 0x51, 0x49, 0x45, 0x43}, /* 90 'Z' */
    {0x00, 0x7F, 0x41, 0x41, 0x00}, /* 91 '[' */
    {0x02, 0x04, 0x08, 0x10, 0x20}, /* 92 '\' */
    {0x00, 0x41, 0x41, 0x7F, 0x00}, /* 93 ']' */
    {0x04, 0x02, 0x01, 0x02, 0x04}, /* 94 '^' */
    {0x40, 0x40, 0x40, 0x40, 0x40}, /* 95 '_' */
};

/* Gray-code quadrature transition lookup table */
static const int8_t QUAD_LUT[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
};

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
    if (step == 0) {
        return 0;
    }
    enc->accum = (int8_t)(enc->accum + step);
    /* Standard EC11 detent = 4 quadrature transitions */
    if (enc->accum >= 4) {
        enc->accum = 0;
        return 1;
    }
    if (enc->accum <= -4) {
        enc->accum = 0;
        return -1;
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

void ats_ui_init(ats_ui_state_t *ui)
{
    if (ui == NULL) {
        return;
    }
    memset(ui, 0, sizeof(*ui));
    ui->mode = ATS_MODE_JEDYNKA_AM; /* Works out-of-the-box without SSB patch; auto-switches if patch present */
    ui->active_param = ATS_PARAM_BFO;
    ui->view = ATS_VIEW_CLOCK;
    ui->lw_freq_khz = SI4732_ECZAS_AM_KHZ;
    ui->bfo_hz = SI4732_ECZAS_BFO_DEFAULT;
    ui->volume = 45u;
    ui->speaker_on = true;
    ui->backlight_pct = 80u;
    ui->dirty_radio = true;
    ui->dirty_backlight = true;
}

void ats_ui_on_rotate(ats_ui_state_t *ui, int8_t delta)
{
    if (ui == NULL || delta == 0) {
        return;
    }
    switch (ui->active_param) {
        case ATS_PARAM_BFO:
            if (ui->mode == ATS_MODE_LW_TUNE) {
                int f = (int)ui->lw_freq_khz + (int)delta;
                if (f < 153) f = 153;
                if (f > 279) f = 279;
                ui->lw_freq_khz = (uint16_t)f;
            } else {
                int b = (int)ui->bfo_hz + (int)delta * 10;
                if (b < SI4732_BFO_MIN_HZ) b = SI4732_BFO_MIN_HZ;
                if (b > SI4732_BFO_MAX_HZ) b = SI4732_BFO_MAX_HZ;
                ui->bfo_hz = (int16_t)b;
            }
            ui->dirty_radio = true;
            break;
        case ATS_PARAM_VOL: {
            int v = (int)ui->volume + (int)delta * 2;
            if (v < 0) v = 0;
            if (v > (int)SI4732_VOL_MAX) v = (int)SI4732_VOL_MAX;
            ui->volume = (uint8_t)v;
            ui->dirty_radio = true;
            break;
        }
        case ATS_PARAM_MODE: {
            int m = ((int)ui->mode + (delta > 0 ? 1 : -1) + ATS_MODE_COUNT) % ATS_MODE_COUNT;
            ui->mode = (ats_radio_mode_t)m;
            ui->dirty_radio = true;
            break;
        }
        case ATS_PARAM_SPEAKER:
            ui->speaker_on = (delta > 0);
            ui->dirty_radio = true;
            break;
        case ATS_PARAM_BACKLIGHT: {
            int bl = (int)ui->backlight_pct + (int)delta * 10;
            if (bl < 10) bl = 10;
            if (bl > 100) bl = 100;
            ui->backlight_pct = (uint8_t)bl;
            ui->dirty_backlight = true;
            break;
        }
        default:
            break;
    }
}

void ats_ui_on_button(ats_ui_state_t *ui, ats_btn_event_t ev)
{
    if (ui == NULL || ev == ATS_BTN_NONE) {
        return;
    }
    if (ev == ATS_BTN_SHORT) {
        ui->active_param = (ats_edit_param_t)(((int)ui->active_param + 1) % ATS_PARAM_COUNT);
    } else if (ev == ATS_BTN_LONG) {
        ui->view = (ats_screen_view_t)(((int)ui->view + 1) % ATS_VIEW_COUNT);
    }
}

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

const char *ats_mode_name(ats_radio_mode_t mode)
{
    switch (mode) {
        case ATS_MODE_ECZAS_SSB:  return "ECZAS-SSB";
        case ATS_MODE_JEDYNKA_AM: return "JEDYNKA-AM";
        case ATS_MODE_LW_TUNE:    return "LW-AM";
        default:                  return "AM";
    }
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

/* ===================== Strip Software Renderer ===================== */

typedef struct {
    int y0;
    int h;
    uint16_t *buf;
    bool swap_bytes;
} strip_ctx_t;

static inline uint16_t encode_px(uint16_t c, bool swap_bytes)
{
    return swap_bytes ? (uint16_t)((c >> 8) | (c << 8)) : c;
}

static void fill_rect(strip_ctx_t *ctx, int x, int y, int w, int h, uint16_t col)
{
    int x1 = x < 0 ? 0 : x;
    int x2 = (x + w) > ATS_LCD_W ? ATS_LCD_W : (x + w);
    int y1 = y < ctx->y0 ? ctx->y0 : y;
    int y2 = (y + h) > (ctx->y0 + ctx->h) ? (ctx->y0 + ctx->h) : (y + h);
    if (x1 >= x2 || y1 >= y2) {
        return;
    }
    uint16_t px = encode_px(col, ctx->swap_bytes);
    for (int ry = y1; ry < y2; ++ry) {
        uint16_t *row = ctx->buf + (size_t)(ry - ctx->y0) * ATS_LCD_W + x1;
        for (int rx = x1; rx < x2; ++rx) {
            *row++ = px;
        }
    }
}

static void draw_bar(strip_ctx_t *ctx, int x, int y, int w, int h, int pct, uint16_t fill_col)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    fill_rect(ctx, x, y, w, h, COL_DARK_BAR);
    int fw = (w * pct) / 100;
    if (fw > 0) {
        fill_rect(ctx, x, y, fw, h, fill_col);
    }
}

static void draw_char(strip_ctx_t *ctx, int x, int y, char ch, int scale, uint16_t col)
{
    if (ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - ('a' - 'A'));
    }
    if (ch < 32 || ch > 95) {
        ch = '?';
    }
    int gh = 7 * scale;
    if (y + gh <= ctx->y0 || y >= ctx->y0 + ctx->h) {
        return;
    }
    const uint8_t *glyph = FONT5X7[ch - 32];
    for (int cx = 0; cx < 5; ++cx) {
        uint8_t bits = glyph[cx];
        for (int cy = 0; cy < 7; ++cy) {
            if ((bits & (1u << cy)) != 0u) {
                fill_rect(ctx, x + cx * scale, y + cy * scale, scale, scale, col);
            }
        }
    }
}

static void draw_text(strip_ctx_t *ctx, int x, int y, const char *s, int scale, uint16_t col)
{
    if (s == NULL) {
        return;
    }
    int adv = 6 * scale;
    for (; *s != '\0'; ++s) {
        draw_char(ctx, x, y, *s, scale, col);
        x += adv;
        if (x >= ATS_LCD_W) {
            break;
        }
    }
}

static void render_header(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    fill_rect(ctx, 0, 0, ATS_LCD_W, 24, COL_HDR);
    fill_rect(ctx, 0, 24, ATS_LCD_W, 1, COL_BORDER);

    uint16_t badge_col = (ui->mode == ATS_MODE_ECZAS_SSB) ? COL_CYAN : COL_AMBER;
    draw_text(ctx, 6, 6, ats_mode_name(ui->mode), 2, badge_col);

    const char *st_txt = tel->wifi_paused_adc ? "WIFI" :
                         (tel->fix_ok ? "FIX" : (tel->frame_sync ? "SYNC" : "WAIT"));
    uint16_t st_col = tel->wifi_paused_adc ? COL_AMBER :
                      (tel->fix_ok ? COL_GREEN : (tel->frame_sync ? COL_CYAN : COL_MUTED));
    fill_rect(ctx, 180, 3, 56, 18, st_col);
    draw_text(ctx, 185, 6, st_txt, 2, COL_BG);

    char bat_buf[16];
    uint8_t pct = ats_battery_mv_to_pct(tel->vbat_mv);
    if (tel->usb_power) {
        snprintf(bat_buf, sizeof(bat_buf), "USB");
    } else {
        snprintf(bat_buf, sizeof(bat_buf), "%u%%", (unsigned)pct);
    }
    uint16_t bat_col = (tel->usb_power || pct >= 35u) ? COL_GREEN :
                       (pct >= 15u ? COL_AMBER : COL_RED);
    draw_text(ctx, 252, 6, bat_buf, 2, bat_col);
}

static void render_clock_body(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char line[48];
    if (tel->has_time) {
        snprintf(line, sizeof(line), "%02u:%02u:%02u",
                 (unsigned)tel->hour, (unsigned)tel->minute, (unsigned)tel->second);
        draw_text(ctx, 18, 34, line, 5, tel->fix_ok ? COL_TEXT : COL_CYAN);
        snprintf(line, sizeof(line), "%04u-%02u-%02u  %s",
                 (unsigned)tel->year, (unsigned)tel->month, (unsigned)tel->day,
                 tel->is_cest ? "CEST" : "CET");
        draw_text(ctx, 52, 74, line, 2, COL_MUTED);
        draw_bar(ctx, 14, 94, 292, 6, ((int)tel->second * 100) / 59, COL_CYAN);
    } else if (ui->mode == ATS_MODE_JEDYNKA_AM || ui->mode == ATS_MODE_LW_TUNE) {
        snprintf(line, sizeof(line), "%u KHZ AM", (unsigned)ats_ui_effective_freq_khz(ui));
        draw_text(ctx, 22, 38, line, 4, COL_AMBER);
        draw_text(ctx, 18, 76, "POLSKIE RADIO JEDYNKA / LW", 2, COL_MUTED);
        draw_bar(ctx, 14, 96, 292, 6, (int)tel->rssi_dbuv, COL_AMBER);
    } else {
        draw_text(ctx, 28, 38, "--:--:--", 5, COL_MUTED);
        if (!tel->patch_loaded) {
            draw_text(ctx, 8, 78, "BRAK PATCHA SSB - WGRAJ W WEB", 1, COL_AMBER);
            draw_text(ctx, 8, 90, "LUB PRZELACZ TRYB NA AM 225K", 1, COL_MUTED);
        } else {
            draw_text(ctx, 24, 78, "SZUKAM NOSNEJ 225 KHZ...", 2, COL_CYAN);
        }
    }

    /* Signal summary bar */
    fill_rect(ctx, 8, 106, 304, 34, COL_CARD);
    snprintf(line, sizeof(line), "CNR %+4.1f DB  RSSI %2u  SNR %2u",
             (double)tel->cnr_db, (unsigned)tel->rssi_dbuv, (unsigned)tel->snr_db);
    draw_text(ctx, 14, 111, line, 1, COL_TEXT);
    draw_text(ctx, 14, 124, "ADC", 1, COL_CYAN);
    draw_bar(ctx, 40, 124, 118, 8, (int)tel->adc_rms_pct,
             tel->adc_rms_pct > 5u ? COL_GREEN : COL_RED);
    snprintf(line, sizeof(line), "BFO %+d HZ", (int)ui->bfo_hz);
    draw_text(ctx, 170, 124, line, 1, COL_AMBER);
}

static void render_diag_body(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char line[56];
    draw_text(ctx, 10, 30, "DIAGNOSTYKA ATS-MINI V4", 2, COL_CYAN);

    snprintf(line, sizeof(line), "SI4732: %s  PATCH: %s  LCD: %s",
             tel->si4732_ok ? "OK" : "ERR",
             tel->patch_loaded ? "TAK" : "BRAK",
             tel->panel_name[0] ? tel->panel_name : "AUTO");
    draw_text(ctx, 10, 52, line, 1, COL_TEXT);

    snprintf(line, sizeof(line), "FREQ: %u KHZ  BFO: %+d HZ  VBAT: %u MV",
             (unsigned)ats_ui_effective_freq_khz(ui), (int)ui->bfo_hz, (unsigned)tel->vbat_mv);
    draw_text(ctx, 10, 66, line, 1, COL_MUTED);

    snprintf(line, sizeof(line), "RSSI: %u DBUV  SNR: %u DB  CNR: %+.1f DB",
             (unsigned)tel->rssi_dbuv, (unsigned)tel->snr_db, (double)tel->cnr_db);
    draw_text(ctx, 10, 80, line, 1, COL_TEXT);

    draw_text(ctx, 10, 96, "RSSI", 1, COL_AMBER);
    draw_bar(ctx, 48, 96, 256, 10, (int)tel->rssi_dbuv, COL_AMBER);

    draw_text(ctx, 10, 112, "ADC2", 1, COL_CYAN);
    draw_bar(ctx, 48, 112, 256, 10, (int)tel->adc_rms_pct,
             tel->adc_rms_pct > 5u ? COL_GREEN : COL_RED);

    const char *hint = tel->wifi_paused_adc ? "WIFI ON: ADC2 WSTRZYMANE (ESP32-S3)"
                     : (tel->adc_rms_pct <= 5u ? "BRAK AUDIO NA IO11 - SPRAWDZ LUT PIN 19"
                                               : "AUDIO IO11 OK - PRZYTRZYMAJ ENKODER = ZEGAR");
    draw_text(ctx, 10, 128, hint, 1, tel->adc_rms_pct > 5u ? COL_GREEN : COL_AMBER);
}

static void render_footer(strip_ctx_t *ctx, const ats_ui_state_t *ui)
{
    fill_rect(ctx, 0, 145, ATS_LCD_W, 25, COL_HDR);
    fill_rect(ctx, 0, 144, ATS_LCD_W, 1, COL_BORDER);

    char item[24];
    const int xs[5] = {4, 72, 134, 198, 258};
    const int ws[5] = {66, 60, 62, 58, 58};

    for (int i = 0; i < ATS_PARAM_COUNT; ++i) {
        bool sel = ((int)ui->active_param == i);
        if (sel) {
            fill_rect(ctx, xs[i], 148, ws[i], 19, COL_CYAN);
        }
        uint16_t fg = sel ? COL_BG : COL_MUTED;
        switch (i) {
            case ATS_PARAM_BFO:
                if (ui->mode == ATS_MODE_LW_TUNE) {
                    snprintf(item, sizeof(item), "F:%u", (unsigned)ui->lw_freq_khz);
                } else {
                    snprintf(item, sizeof(item), "B:%+d", (int)ui->bfo_hz);
                }
                break;
            case ATS_PARAM_VOL:
                snprintf(item, sizeof(item), "VOL:%u", (unsigned)ui->volume);
                break;
            case ATS_PARAM_MODE:
                snprintf(item, sizeof(item), "%s",
                         ui->mode == ATS_MODE_ECZAS_SSB ? "M:SSB" :
                         (ui->mode == ATS_MODE_JEDYNKA_AM ? "M:AM" : "M:LW"));
                break;
            case ATS_PARAM_SPEAKER:
                snprintf(item, sizeof(item), "SPK:%s", ui->speaker_on ? "ON" : "OF");
                break;
            case ATS_PARAM_BACKLIGHT:
            default:
                snprintf(item, sizeof(item), "BL:%u", (unsigned)ui->backlight_pct);
                break;
        }
        draw_text(ctx, xs[i] + 3, 154, item, 1, fg);
    }
}

void ats_ui_render_strip(const ats_ui_state_t *ui,
                         const ats_ui_telemetry_t *tel,
                         int y0,
                         int strip_h,
                         uint16_t *rgb565_buf,
                         bool swap_bytes)
{
    if (ui == NULL || tel == NULL || rgb565_buf == NULL || strip_h <= 0) {
        return;
    }
    if (y0 < 0 || y0 >= ATS_LCD_H) {
        return;
    }
    if (y0 + strip_h > ATS_LCD_H) {
        strip_h = ATS_LCD_H - y0;
    }

    strip_ctx_t ctx = {y0, strip_h, rgb565_buf, swap_bytes};
    fill_rect(&ctx, 0, y0, ATS_LCD_W, strip_h, COL_BG);

    render_header(&ctx, ui, tel);
    if (ui->view == ATS_VIEW_CLOCK) {
        render_clock_body(&ctx, ui, tel);
    } else {
        render_diag_body(&ctx, ui, tel);
    }
    render_footer(&ctx, ui);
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
        "ATS mode=%s freq=%u bfo=%d rssi=%u snr=%u vol=%u spk=%d bl=%u "
        "vbat=%u batpct=%u usb=%d adc=%u si4732=%d patch=%d wifi_pause=%d panel=%s",
        ats_mode_name(ui->mode),
        (unsigned)ats_ui_effective_freq_khz(ui),
        (int)ui->bfo_hz,
        (unsigned)tel->rssi_dbuv,
        (unsigned)tel->snr_db,
        (unsigned)ui->volume,
        ui->speaker_on ? 1 : 0,
        (unsigned)ui->backlight_pct,
        (unsigned)tel->vbat_mv,
        (unsigned)ats_battery_mv_to_pct(tel->vbat_mv),
        tel->usb_power ? 1 : 0,
        (unsigned)tel->adc_rms_pct,
        tel->si4732_ok ? 1 : 0,
        tel->patch_loaded ? 1 : 0,
        tel->wifi_paused_adc ? 1 : 0,
        tel->panel_name[0] ? tel->panel_name : "NONE"
    );
    if (n < 0) {
        out[0] = '\0';
        return 0u;
    }
    return (size_t)n < out_cap ? (size_t)n : (out_cap - 1u);
}
