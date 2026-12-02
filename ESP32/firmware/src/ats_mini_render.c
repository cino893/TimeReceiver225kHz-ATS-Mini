#include "ats_mini_ui.h"
#include "ats_mini_font.h"
#include "usb_mode_proto.h"

#include <stdio.h>
#include <string.h>

/* RGB565 helper (5-6-5) */
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | (((b) & 0xF8u) >> 3)))

#define COL_BG         RGB565(9, 15, 29)
#define COL_HDR        RGB565(16, 30, 56)
#define COL_CARD       RGB565(19, 34, 62)
#define COL_CARD_HI    RGB565(26, 48, 86)
#define COL_BORDER     RGB565(48, 78, 122)
#define COL_TEXT       RGB565(244, 248, 255)
#define COL_MUTED      RGB565(152, 168, 192)
#define COL_CYAN       RGB565(56, 189, 248)
#define COL_GREEN      RGB565(34, 197, 94)
#define COL_AMBER      RGB565(251, 191, 36)
#define COL_RED        RGB565(239, 68, 68)
#define COL_PURPLE     RGB565(168, 85, 247)
#define COL_OFF_PILL   RGB565(51, 65, 85)
#define COL_DARK_BAR   RGB565(30, 43, 66)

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

static void draw_rect_frame(strip_ctx_t *ctx, int x, int y, int w, int h, uint16_t col)
{
    fill_rect(ctx, x, y, w, 1, col);
    fill_rect(ctx, x, y + h - 1, w, 1, col);
    fill_rect(ctx, x, y, 1, h, col);
    fill_rect(ctx, x + w - 1, y, 1, h, col);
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

/* Crisp graphical 12x12 checkbox: green filled with dark checkmark when checked, empty frame when unchecked. */
static void draw_checkbox(strip_ctx_t *ctx, int x, int y, bool checked, bool focused)
{
    if (checked) {
        fill_rect(ctx, x, y, 12, 12, COL_GREEN);
        draw_rect_frame(ctx, x, y, 12, 12, focused ? COL_TEXT : COL_GREEN);
        /* Crisp 2px-thick checkmark inside 12x12 box */
        fill_rect(ctx, x + 2, y + 6, 2, 2, COL_BG);
        fill_rect(ctx, x + 3, y + 7, 2, 2, COL_BG);
        fill_rect(ctx, x + 4, y + 8, 2, 2, COL_BG);
        fill_rect(ctx, x + 5, y + 7, 2, 2, COL_BG);
        fill_rect(ctx, x + 6, y + 6, 2, 2, COL_BG);
        fill_rect(ctx, x + 7, y + 5, 2, 2, COL_BG);
        fill_rect(ctx, x + 8, y + 4, 2, 2, COL_BG);
        fill_rect(ctx, x + 9, y + 3, 2, 2, COL_BG);
    } else {
        fill_rect(ctx, x, y, 12, 12, COL_BG);
        draw_rect_frame(ctx, x, y, 12, 12, focused ? COL_CYAN : COL_MUTED);
    }
}

static void draw_glyph(strip_ctx_t *ctx, int x, int y, uint32_t cp, int scale, uint16_t col)
{
    int gh = ATS_FONT_H * scale;
    if (y + gh <= ctx->y0 || y >= ctx->y0 + ctx->h) {
        return;
    }
    const ats_glyph_t *g = ats_font_lookup(cp);
    for (int gy = 0; gy < ATS_FONT_H; ++gy) {
        uint8_t row = g->rows[gy];
        if (row == 0u) {
            continue;
        }
        int py = y + gy * scale;
        if (py + scale <= ctx->y0 || py >= ctx->y0 + ctx->h) {
            continue;
        }
        for (int gx = 0; gx < ATS_FONT_W; ++gx) {
            if ((row & (uint8_t)(1u << (ATS_FONT_W - 1 - gx))) != 0u) {
                fill_rect(ctx, x + gx * scale, py, scale, scale, col);
            }
        }
    }
}

static void draw_text(strip_ctx_t *ctx, int x, int y, const char *utf8, int scale, uint16_t col)
{
    if (utf8 == NULL || scale <= 0) {
        return;
    }
    int adv = ATS_FONT_ADV * scale;
    const char *p = utf8;
    for (;;) {
        uint32_t cp = ats_utf8_next(&p);
        if (cp == 0u) {
            break;
        }
        draw_glyph(ctx, x, y, cp, scale, col);
        x += adv;
        if (x >= ATS_LCD_W) {
            break;
        }
    }
}

static void draw_text_centered(strip_ctx_t *ctx, int cx, int y, const char *utf8, int scale, uint16_t col)
{
    int w = ats_font_measure_px(utf8, scale);
    draw_text(ctx, cx - (w / 2), y, utf8, scale, col);
}

static void draw_text_right(strip_ctx_t *ctx, int right_x, int y, const char *utf8, int scale, uint16_t col)
{
    int w = ats_font_measure_px(utf8, scale);
    draw_text(ctx, right_x - w, y, utf8, scale, col);
}

static int cnr_to_pct(float cnr_db)
{
    int pct = (int)((cnr_db + 5.0f) * (100.0f / 35.0f));
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return pct;
}

static int rssi_to_pct(uint8_t rssi_dbuv)
{
    int pct = ((int)rssi_dbuv * 100) / 80;
    if (pct > 100) pct = 100;
    return pct;
}

static void draw_battery_widget(strip_ctx_t *ctx, const ats_ui_telemetry_t *tel)
{
    uint8_t pct = ats_battery_mv_to_pct(tel->vbat_mv);
    uint16_t col = tel->usb_power ? COL_CYAN :
                   (pct >= 35u ? COL_GREEN : (pct >= 15u ? COL_AMBER : COL_RED));
    draw_rect_frame(ctx, 244, 6, 24, 12, col);
    fill_rect(ctx, 268, 9, 2, 6, col);
    int fw = tel->usb_power ? 20 : ((int)pct * 20) / 100;
    if (fw > 0) {
        fill_rect(ctx, 246, 8, fw, 8, col);
    }
    char bat_buf[12];
    if (tel->usb_power) {
        snprintf(bat_buf, sizeof(bat_buf), "USB");
    } else {
        snprintf(bat_buf, sizeof(bat_buf), "%u%%", (unsigned)pct);
    }
    draw_text(ctx, 274, 7, bat_buf, 1, col);
}

static void draw_sync_pill(strip_ctx_t *ctx, int x, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    const char *st_txt;
    uint16_t st_bg;
    uint16_t st_fg = COL_BG;
    if (tel->wifi_sync_window) {
        /* xx:57 time-listen window: cyan pill with a 2 px amber frame */
        fill_rect(ctx, x, 3, 68, 18, COL_CYAN);
        draw_rect_frame(ctx, x, 3, 68, 18, COL_AMBER);
        draw_rect_frame(ctx, x + 1, 4, 66, 16, COL_AMBER);
        draw_text_centered(ctx, x + 34, 7, "NASŁUCH", 1, COL_BG);
        return;
    }
    if (tel->wifi_paused_adc || ui->wifi_on) {
        st_txt = "Wi-Fi WŁ";
        st_bg = COL_PURPLE;
        st_fg = COL_TEXT;
    } else if (tel->fix_ok) {
        st_txt = "SYNCHR.";
        st_bg = COL_GREEN;
    } else if (tel->frame_sync) {
        st_txt = "ODBIÓR";
        st_bg = COL_CYAN;
    } else {
        st_txt = "SZUKAM";
        st_bg = COL_AMBER;
    }
    fill_rect(ctx, x, 3, 68, 18, st_bg);
    draw_text_centered(ctx, x + 34, 7, st_txt, 1, st_fg);
}

static void format_wifi_summary(char *out, size_t cap, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    if (tel->wifi_sync_window) {
        snprintf(out, cap, "NASŁUCH CZASU 225 kHz (Wi-Fi za %u:%02u)",
                 (unsigned)(tel->wifi_sync_rem_s / 60u), (unsigned)(tel->wifi_sync_rem_s % 60u));
    } else if (tel->wifi_state == ATS_WIFI_CONNECTED && tel->wifi_ip[0] != '\0') {
        snprintf(out, cap, "HTTP/NTP: %s", tel->wifi_ip);
    } else if (tel->wifi_state == ATS_WIFI_AP) {
        const char *ssid = tel->wifi_ssid[0] ? tel->wifi_ssid : ATS_DEFAULT_HOSTNAME;
        const char *ip = tel->wifi_ip[0] ? tel->wifi_ip : "192.168.4.1";
        snprintf(out, cap, "AP: %s  %s", ssid, ip);
    } else if (tel->wifi_state == ATS_WIFI_CONNECTING || ui->wifi_on) {
        snprintf(out, cap, "Wi-Fi: Łączenie / start serwera...");
    } else {
        snprintf(out, cap, "Serwer HTTP/Wi-Fi: WYŁ (Menu → włącz)");
    }
}

static uint16_t net_color(const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    if (tel->wifi_sync_window) {
        return COL_CYAN;
    }
    return (tel->wifi_state == ATS_WIFI_CONNECTED) ? COL_GREEN :
           (tel->wifi_state == ATS_WIFI_AP ? COL_PURPLE :
           (ui->wifi_on ? COL_AMBER : COL_MUTED));
}

/* Network status line + right-aligned "Synchr. :57" hint (only if it fits without overlap). */
static void draw_net_line(strip_ctx_t *ctx, int x, int y, int right_x,
                          const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char line[64];
    format_wifi_summary(line, sizeof(line), ui, tel);
    draw_text(ctx, x, y, line, 1, net_color(ui, tel));
    if (tel->wifi_sync_auto && !tel->wifi_sync_window && tel->has_time) {
        static const char hint[] = "Synchr. :57";
        int lw = ats_font_measure_px(line, 1);
        int hw = ats_font_measure_px(hint, 1);
        if (x + lw + 12 <= right_x - hw) {
            draw_text_right(ctx, right_x, y, hint, 1, COL_CYAN);
        }
    }
}

static void render_header(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    fill_rect(ctx, 0, 0, ATS_LCD_W, 24, COL_HDR);
    fill_rect(ctx, 0, 24, ATS_LCD_W, 1, COL_BORDER);

    if (ui->view == ATS_VIEW_MENU) {
        char idx_buf[16];
        draw_text(ctx, 8, 2, "MENU PROJEKTU", 2, COL_CYAN);
        snprintf(idx_buf, sizeof(idx_buf), "%u/%u", (unsigned)(ui->menu_cursor + 1u), (unsigned)ATS_MENU_COUNT);
        draw_text_right(ctx, 236, 7, idx_buf, 1, COL_MUTED);
        draw_battery_widget(ctx, tel);
        return;
    }
    if (ui->view == ATS_VIEW_ECZAS_TAB) {
        draw_text(ctx, 8, 2, "e-CzasPL", 2, COL_CYAN);
        draw_sync_pill(ctx, 118, ui, tel);
        draw_battery_widget(ctx, tel);
        return;
    }

    uint16_t mode_col = (ui->mode == ATS_MODE_ECZAS_SSB) ? COL_CYAN : COL_AMBER;
    fill_rect(ctx, 4, 3, 84, 18, COL_CARD);
    draw_rect_frame(ctx, 4, 3, 84, 18, mode_col);
    draw_text_centered(ctx, 46, 7, ats_mode_label_pl(ui->mode), 1, mode_col);

    draw_sync_pill(ctx, 93, ui, tel);

    bool sync_win = tel->wifi_sync_window;
    bool wifi_act = sync_win || ui->wifi_on || (tel->wifi_state != ATS_WIFI_OFF);
    uint16_t wf_col = sync_win ? COL_CYAN :
                      (tel->wifi_state == ATS_WIFI_CONNECTED) ? COL_GREEN :
                      (tel->wifi_state == ATS_WIFI_AP ? COL_PURPLE :
                      (wifi_act ? COL_AMBER : COL_MUTED));
    fill_rect(ctx, 166, 3, 72, 18, COL_CARD);
    draw_rect_frame(ctx, 166, 3, 72, 18, wifi_act ? wf_col : COL_BORDER);
    fill_rect(ctx, 171, 14, 2, 4, wf_col);
    fill_rect(ctx, 175, 11, 2, 7, wifi_act ? wf_col : COL_OFF_PILL);
    fill_rect(ctx, 179, 8, 2, 10,
              (tel->wifi_state == ATS_WIFI_CONNECTED || tel->wifi_state == ATS_WIFI_AP) ? wf_col : COL_OFF_PILL);
    if (sync_win) {
        char cd[16];
        snprintf(cd, sizeof(cd), "za %u:%02u",
                 (unsigned)(tel->wifi_sync_rem_s / 60u), (unsigned)(tel->wifi_sync_rem_s % 60u));
        draw_text(ctx, 185, 7, cd, 1, wf_col);
    } else {
        draw_text(ctx, 185, 7, wifi_act ? "Wi-Fi" : "WYŁ", 1, wf_col);
    }

    draw_battery_widget(ctx, tel);
}

static void render_clock_screen(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char line[64];

    if (tel->has_time) {
        snprintf(line, sizeof(line), "%02u:%02u:%02u",
                 (unsigned)tel->hour, (unsigned)tel->minute, (unsigned)tel->second);
        draw_text_centered(ctx, ATS_LCD_W / 2, 26, line, 4, tel->fix_ok ? COL_TEXT : COL_CYAN);

        snprintf(line, sizeof(line), "%s %02u.%02u.%04u %s",
                 ats_polish_weekday(tel->year, tel->month, tel->day),
                 (unsigned)tel->day, (unsigned)tel->month, (unsigned)tel->year,
                 tel->is_cest ? "CEST" : "CET");
        draw_text_centered(ctx, ATS_LCD_W / 2, 69, line, 1, COL_TEXT);

        int sec_pct = ((int)tel->second * 100) / 59;
        draw_bar(ctx, 14, 83, 292, 7, sec_pct, tel->fix_ok ? COL_GREEN : COL_CYAN);
        fill_rect(ctx, 14 + 73, 83, 1, 7, COL_BG);
        fill_rect(ctx, 14 + 146, 83, 1, 7, COL_BG);
        fill_rect(ctx, 14 + 219, 83, 1, 7, COL_BG);
    } else {
        draw_text_centered(ctx, ATS_LCD_W / 2, 26, "--:--:--", 4, COL_MUTED);
        const char *msg = "Oczekiwanie na ramkę e-CzasPL...";
        uint16_t msg_col = COL_CYAN;
        if (tel->wifi_paused_adc) {
            msg = "Wi-Fi WŁ — odbiór ADC2 (IO11) wstrzymany";
            msg_col = COL_PURPLE;
        } else if (ui->mode != ATS_MODE_ECZAS_SSB) {
            msg = "Tryb AM — czas e-CzasPL wymaga patcha SSB";
            msg_col = COL_AMBER;
        } else if (!tel->patch_loaded) {
            msg = "Brak patcha SSB — wgraj w Web Monitorze";
            msg_col = COL_AMBER;
        }
        draw_text_centered(ctx, ATS_LCD_W / 2, 69, msg, 1, msg_col);
        draw_bar(ctx, 14, 83, 292, 7, rssi_to_pct(tel->rssi_dbuv), COL_AMBER);
    }

    fill_rect(ctx, 6, 95, 308, 45, COL_CARD);
    draw_rect_frame(ctx, 6, 95, 308, 45, COL_BORDER);

    draw_text(ctx, 12, 100, "CNR", 1, COL_CYAN);
    draw_bar(ctx, 36, 102, 66, 7, cnr_to_pct(tel->cnr_db),
             tel->cnr_db >= 14.0f ? COL_GREEN : (tel->cnr_db >= 6.0f ? COL_AMBER : COL_RED));
    snprintf(line, sizeof(line), "%+4.1f dB", (double)tel->cnr_db);
    draw_text(ctx, 108, 100, line, 1, COL_TEXT);

    snprintf(line, sizeof(line), "RSSI %2u  SNR %2u", (unsigned)tel->rssi_dbuv, (unsigned)tel->snr_db);
    draw_text_right(ctx, 306, 100, line, 1, COL_AMBER);
    fill_rect(ctx, 10, 115, 300, 1, COL_BORDER);

    draw_net_line(ctx, 12, 122, 306, ui, tel);

    fill_rect(ctx, 0, 144, ATS_LCD_W, 26, COL_HDR);
    fill_rect(ctx, 0, 144, ATS_LCD_W, 1, COL_BORDER);
    if (ui->mode == ATS_MODE_ECZAS_SSB && tel->ssb_active) {
        snprintf(line, sizeof(line), "Poziom ADC stały (58) | Głośnik: %s",
                 ui->speaker_on ? "WŁ" : "WYŁ");
        draw_text(ctx, 8, 152, line, 1, COL_TEXT);
        draw_text_right(ctx, 314, 152, "Klik:Menu", 1, COL_CYAN);
    } else if (ui->mode == ATS_MODE_ECZAS_SSB) {
        /* No active SSB patch: the SI4732 is on 225 kHz AM at the user volume. */
        snprintf(line, sizeof(line), "Głośn: %2u | %u kHz AM", (unsigned)ui->volume,
                 (unsigned)ats_ui_tuned_freq_khz(ui, false));
        draw_text(ctx, 8, 152, line, 1, COL_TEXT);
        draw_text_right(ctx, 314, 152, "Klik:Menu | Długi:Ekran", 1, COL_CYAN);
    } else if (ui->mode == ATS_MODE_LW_TUNE) {
        snprintf(line, sizeof(line), "Głośn: %2u | %u kHz", (unsigned)ui->volume, (unsigned)ui->lw_freq_khz);
        draw_text(ctx, 8, 152, line, 1, COL_TEXT);
        draw_text_right(ctx, 314, 152, "Klik:Menu | Długi:Ekran", 1, COL_CYAN);
    } else {
        snprintf(line, sizeof(line), "Głośn: %2u | BFO: %+d Hz", (unsigned)ui->volume, (int)ui->bfo_hz);
        draw_text(ctx, 8, 152, line, 1, COL_TEXT);
        draw_text_right(ctx, 314, 152, "Klik:Menu | Długi:Ekran", 1, COL_CYAN);
    }
}

static void render_radio_screen(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char line[64];

    fill_rect(ctx, 6, 28, 308, 28, COL_CARD);
    draw_rect_frame(ctx, 6, 28, 308, 28, COL_AMBER);
    if (ui->mode == ATS_MODE_LW_TUNE) {
        snprintf(line, sizeof(line), "FALE DŁUGIE %u kHz AM", (unsigned)ui->lw_freq_khz);
    } else {
        snprintf(line, sizeof(line), "PR JEDYNKA 225 kHz AM");
    }
    draw_text_centered(ctx, ATS_LCD_W / 2, 32, line, 2, COL_AMBER);

    draw_text(ctx, 8, 60, "Jakość sygnału", 1, COL_CYAN);
    snprintf(line, sizeof(line), "RSSI %2u dBµV | SNR %2u dB",
             (unsigned)tel->rssi_dbuv, (unsigned)tel->snr_db);
    draw_text_right(ctx, 312, 60, line, 1, COL_TEXT);
    uint16_t sm_col = tel->rssi_dbuv >= 35u ? COL_GREEN : (tel->rssi_dbuv >= 20u ? COL_AMBER : COL_RED);
    draw_bar(ctx, 8, 72, 304, 8, rssi_to_pct(tel->rssi_dbuv), sm_col);

    fill_rect(ctx, 6, 85, 151, 26, COL_CARD);
    draw_rect_frame(ctx, 6, 85, 151, 26, ui->speaker_on ? COL_GREEN : COL_BORDER);
    snprintf(line, sizeof(line), "Głośnik: %s", ui->speaker_on ? "WŁ" : "WYŁ");
    draw_text(ctx, 12, 87, line, 1, ui->speaker_on ? COL_GREEN : COL_MUTED);
    snprintf(line, sizeof(line), "Głośność: %u/63", (unsigned)ui->volume);
    draw_text(ctx, 12, 99, line, 1, COL_TEXT);

    fill_rect(ctx, 163, 85, 151, 26, COL_CARD);
    draw_rect_frame(ctx, 163, 85, 151, 26, ui->dnr_on ? COL_GREEN : COL_BORDER);
    draw_text(ctx, 169, 87, "Filtr szumów USB", 1, COL_MUTED);
    draw_text(ctx, 169, 99, ui->dnr_on ? "DNR (USB): WŁ" : "DNR (USB): WYŁ", 1,
              ui->dnr_on ? COL_GREEN : COL_TEXT);

    bool usb_uac = usb_mode_info((eczas_usb_mode_t)ui->usb_mode)->has_uac;
    fill_rect(ctx, 6, 114, 151, 26, COL_CARD);
    draw_rect_frame(ctx, 6, 114, 151, 26, usb_uac ? COL_CYAN : COL_BORDER);
    draw_text(ctx, 12, 116, "Tryb USB", 1, COL_MUTED);
    draw_text(ctx, 12, 128, usb_mode_label_pl((eczas_usb_mode_t)ui->usb_mode), 1,
              usb_uac ? COL_CYAN : COL_TEXT);

    bool sync_win = tel->wifi_sync_window;
    bool srv_on = !sync_win && (tel->wifi_state == ATS_WIFI_CONNECTED || tel->wifi_state == ATS_WIFI_AP);
    fill_rect(ctx, 163, 114, 151, 26, COL_CARD);
    draw_rect_frame(ctx, 163, 114, 151, 26, sync_win ? COL_CYAN : (srv_on ? COL_PURPLE : COL_BORDER));
    if (sync_win) {
        draw_text(ctx, 169, 116, "NASŁUCH CZASU", 1, COL_CYAN);
        snprintf(line, sizeof(line), "Wi-Fi za %u:%02u",
                 (unsigned)(tel->wifi_sync_rem_s / 60u), (unsigned)(tel->wifi_sync_rem_s % 60u));
        draw_text(ctx, 169, 128, line, 1, COL_AMBER);
    } else if (srv_on) {
        const char *ip = tel->wifi_ip[0] ? tel->wifi_ip : "192.168.4.1";
        draw_text(ctx, 169, 116, "Serwer HTTP/NTP: WŁ", 1, COL_PURPLE);
        snprintf(line, sizeof(line), "http://%s", ip);
        draw_text(ctx, 169, 128, line, 1, COL_GREEN);
    } else {
        draw_text(ctx, 169, 116, "Serwer HTTP/NTP", 1, COL_MUTED);
        if (ui->wifi_on) {
            draw_text(ctx, 169, 128, "Uruchamianie Wi-Fi...", 1, COL_AMBER);
        } else {
            draw_text(ctx, 169, 128, "Wyłączony (WYŁ)", 1, COL_TEXT);
        }
    }

    fill_rect(ctx, 0, 144, ATS_LCD_W, 26, COL_HDR);
    fill_rect(ctx, 0, 144, ATS_LCD_W, 1, COL_BORDER);
    snprintf(line, sizeof(line), "Obrót: Głośność %u/63", (unsigned)ui->volume);
    draw_text(ctx, 8, 152, line, 1, COL_TEXT);
    draw_text_right(ctx, 314, 152, "Klik:Menu | Długi:Ekran", 1, COL_CYAN);
}

static void render_antenna_screen(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char line[64];

    draw_text(ctx, 8, 27, "STROJENIE ANTENY 225 kHz", 1, COL_CYAN);
    snprintf(line, sizeof(line), "LCD: %s", tel->panel_name[0] ? tel->panel_name : "AUTO");
    draw_text_right(ctx, 312, 27, line, 1, COL_MUTED);

    draw_text(ctx, 8, 40, "Jakość e-CzasPL (CNR)", 1, COL_TEXT);
    snprintf(line, sizeof(line), "%+5.1f dB", (double)tel->cnr_db);
    uint16_t cnr_col = tel->cnr_db >= 14.0f ? COL_GREEN : (tel->cnr_db >= 6.0f ? COL_AMBER : COL_RED);
    draw_text_right(ctx, 312, 40, line, 1, cnr_col);
    draw_bar(ctx, 8, 51, 304, 8, cnr_to_pct(tel->cnr_db), cnr_col);

    draw_text(ctx, 8, 63, "Wejście ADC (IO11)", 1, COL_TEXT);
    const char *adc_badge;
    uint16_t adc_col;
    if (tel->wifi_sync_window) {
        /* ADC2 (IO11) is running again during the xx:57 time-listen window */
        snprintf(line, sizeof(line), "NASŁUCH CZASU %u%%", (unsigned)tel->adc_rms_pct);
        adc_badge = line;
        adc_col = COL_CYAN;
    } else if (tel->wifi_paused_adc) {
        adc_badge = "WSTRZ. (Wi-Fi)";
        adc_col = COL_PURPLE;
    } else if (tel->adc_rms_pct >= 15u) {
        snprintf(line, sizeof(line), "SYGNAŁ OK %u%%", (unsigned)tel->adc_rms_pct);
        adc_badge = line;
        adc_col = COL_GREEN;
    } else if (tel->adc_rms_pct >= 5u) {
        snprintf(line, sizeof(line), "SŁABY %u%%", (unsigned)tel->adc_rms_pct);
        adc_badge = line;
        adc_col = COL_AMBER;
    } else {
        adc_badge = "BRAK IO11";
        adc_col = COL_RED;
    }
    draw_text_right(ctx, 312, 63, adc_badge, 1, adc_col);
    draw_bar(ctx, 8, 74, 304, 8, (int)tel->adc_rms_pct, adc_col);

    draw_text(ctx, 8, 86, "SI4732 RSSI / SNR", 1, COL_TEXT);
    snprintf(line, sizeof(line), "%2u dBµV | %2u dB", (unsigned)tel->rssi_dbuv, (unsigned)tel->snr_db);
    uint16_t rssi_col = tel->rssi_dbuv >= 35u ? COL_GREEN : (tel->rssi_dbuv >= 20u ? COL_AMBER : COL_RED);
    draw_text_right(ctx, 312, 86, line, 1, COL_AMBER);
    draw_bar(ctx, 8, 97, 304, 8, rssi_to_pct(tel->rssi_dbuv), rssi_col);

    fill_rect(ctx, 6, 110, 308, 30, COL_CARD);
    draw_rect_frame(ctx, 6, 110, 308, 30, COL_BORDER);
    if (tel->f_if_hz > 100.0f) {
        snprintf(line, sizeof(line), "BFO: %+d Hz | IF: %.1f Hz",
                 (int)ui->bfo_hz, (double)tel->f_if_hz);
    } else {
        snprintf(line, sizeof(line), "BFO: %+d Hz  |  SI4732: %s",
                 (int)ui->bfo_hz, tel->si4732_ok ? "OK" : "BŁĄD");
    }
    draw_text(ctx, 12, 113, line, 1, COL_TEXT);
    draw_text(ctx, 12, 126,
              tel->patch_loaded ? "Patch SSB: WGRANY (NVS)"
                                : "Patch SSB: BRAK (wgraj w Web Monitorze)",
              1, tel->patch_loaded ? COL_GREEN : COL_AMBER);

    fill_rect(ctx, 0, 144, ATS_LCD_W, 26, COL_HDR);
    fill_rect(ctx, 0, 144, ATS_LCD_W, 1, COL_BORDER);
    if (ui->mode == ATS_MODE_LW_TUNE) {
        snprintf(line, sizeof(line), "Obrót: %u kHz (±1)", (unsigned)ui->lw_freq_khz);
    } else {
        snprintf(line, sizeof(line), "Obrót: BFO %+d Hz (±%d)", (int)ui->bfo_hz, ATS_BFO_UI_STEP_HZ);
    }
    draw_text(ctx, 8, 152, line, 1, COL_AMBER);
    draw_text_right(ctx, 314, 152, "Klik:Menu | Długi:Ekran", 1, COL_CYAN);
}

static void draw_scrollbar(strip_ctx_t *ctx, int y, int h, uint8_t scroll, uint8_t visible, uint8_t total)
{
    fill_rect(ctx, 314, y, 4, h, COL_DARK_BAR);
    if (total <= visible) {
        fill_rect(ctx, 314, y, 4, h, COL_CYAN);
        return;
    }
    int thumb_h = (h * (int)visible) / (int)total;
    if (thumb_h < 12) thumb_h = 12;
    int max_sc = (int)(total - visible);
    int thumb_y = y + ((h - thumb_h) * (int)scroll) / max_sc;
    fill_rect(ctx, 314, thumb_y, 4, thumb_h, COL_CYAN);
}

static void render_eczas_tab_screen(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char line[64];

    /* Compact live e-CzasPL view header card (y=26..58) */
    fill_rect(ctx, 4, 26, 312, 32, COL_CARD);
    draw_rect_frame(ctx, 4, 26, 312, 32, COL_BORDER);

    if (tel->has_time) {
        snprintf(line, sizeof(line), "%02u:%02u:%02u",
                 (unsigned)tel->hour, (unsigned)tel->minute, (unsigned)tel->second);
    } else {
        snprintf(line, sizeof(line), "--:--:--");
    }
    draw_text(ctx, 10, 29, line, 1, tel->has_time ? COL_TEXT : COL_MUTED);

    snprintf(line, sizeof(line), "CNR %+4.1fdB", (double)tel->cnr_db);
    draw_text(ctx, 78, 29, line, 1, tel->cnr_db >= 14.0f ? COL_GREEN : COL_AMBER);

    if (tel->wifi_paused_adc) {
        draw_text_right(ctx, 310, 29, "IO11: WSTRZ.", 1, COL_PURPLE);
    } else {
        snprintf(line, sizeof(line), "IO11: %u%%", (unsigned)tel->adc_rms_pct);
        draw_text_right(ctx, 310, 29, line, 1, tel->adc_rms_pct >= 15u ? COL_GREEN : COL_AMBER);
    }

    if (tel->wifi_sync_window) {
        snprintf(line, sizeof(line), "NASŁUCH CZASU (Wi-Fi za %u:%02u)",
                 (unsigned)(tel->wifi_sync_rem_s / 60u), (unsigned)(tel->wifi_sync_rem_s % 60u));
        draw_text(ctx, 10, 44, line, 1, COL_CYAN);
    } else {
        draw_net_line(ctx, 10, 44, 310, ui, tel);
    }

    /* Scrollable graphical checkbox list (4 visible rows, y=61..140) */
    for (int slot = 0; slot < ATS_ECZAS_VISIBLE_ROWS; ++slot) {
        int idx = (int)ui->eczas_scroll + slot;
        if (idx >= ATS_ECZAS_TAB_COUNT) {
            break;
        }
        int ry = 61 + slot * 20;
        bool sel = (idx == (int)ui->eczas_cursor);
        fill_rect(ctx, 4, ry, 306, 18, sel ? COL_CARD_HI : COL_CARD);
        if (sel) {
            fill_rect(ctx, 4, ry, 3, 18, COL_CYAN);
            draw_rect_frame(ctx, 4, ry, 306, 18, COL_CYAN);
        }

        ats_eczas_tab_item_t item = (ats_eczas_tab_item_t)idx;
        if (item == ATS_ECZAS_USB_MODE) {
            bool editing = sel && ui->eczas_editing;
            const char *val = usb_mode_label_pl((eczas_usb_mode_t)(editing ? ui->usb_mode_sel : ui->usb_mode));
            if (editing) {
                fill_rect(ctx, 4, ry, 3, 18, COL_AMBER);
                draw_rect_frame(ctx, 4, ry, 306, 18, COL_AMBER);
            }
            draw_text(ctx, 12, ry + 4, "•", 1, COL_CYAN);
            draw_text(ctx, 28, ry + 4, ats_eczas_tab_label_pl(item), 1, sel ? COL_TEXT : COL_MUTED);
            if (editing) {
                int vw = ats_font_measure_px(val, 1) + 10;
                fill_rect(ctx, 307 - vw, ry + 2, vw, 14, COL_AMBER);
                draw_text_right(ctx, 302, ry + 4, val, 1, COL_BG);
            } else {
                draw_text_right(ctx, 304, ry + 4, val, 1, sel ? COL_AMBER : COL_TEXT);
            }
        } else if (item <= ATS_ECZAS_SPEAKER) {
            bool checked = (item == ATS_ECZAS_HTTP_WIFI) ? ui->wifi_on :
                           (item == ATS_ECZAS_DNR)       ? ui->dnr_on :
                                                           ui->speaker_on;
            draw_checkbox(ctx, 10, ry + 3, checked, sel);
            draw_text(ctx, 28, ry + 4, ats_eczas_tab_label_pl(item), 1, sel ? COL_TEXT : COL_MUTED);
            if (item == ATS_ECZAS_HTTP_WIFI && checked && tel->wifi_sync_window) {
                draw_text_right(ctx, 304, ry + 4, "NASŁUCH", 1, COL_CYAN);
            } else {
                draw_text_right(ctx, 304, ry + 4, checked ? "WŁ" : "WYŁ", 1,
                                checked ? COL_GREEN : COL_MUTED);
            }
        } else {
            const char *ico = (item == ATS_ECZAS_BACK) ? "←" : "→";
            draw_text(ctx, 12, ry + 4, ico, 1, COL_CYAN);
            draw_text(ctx, 28, ry + 4, ats_eczas_tab_label_pl(item), 1, sel ? COL_CYAN : COL_TEXT);
        }
    }

    draw_scrollbar(ctx, 61, 78, ui->eczas_scroll, ATS_ECZAS_VISIBLE_ROWS, ATS_ECZAS_TAB_COUNT);

    fill_rect(ctx, 0, 144, ATS_LCD_W, 26, COL_HDR);
    fill_rect(ctx, 0, 144, ATS_LCD_W, 1, COL_BORDER);
    if (ui->eczas_editing) {
        draw_text(ctx, 8, 152, "Tryb USB: Obrót = wybór | Klik = zapis", 1, COL_AMBER);
    } else {
        draw_text(ctx, 8, 152, "Klik: zaznacz / otwórz", 1, COL_TEXT);
        draw_text_right(ctx, 314, 152, "Długi: Menu", 1, COL_CYAN);
    }
}

static void render_menu_screen(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char val_buf[32];

    for (int slot = 0; slot < ATS_MENU_VISIBLE_ROWS; ++slot) {
        int idx = (int)ui->menu_scroll + slot;
        if (idx >= ATS_MENU_COUNT) {
            break;
        }
        int ry = 26 + slot * 23;
        bool sel = (idx == (int)ui->menu_cursor);
        bool editing = sel && ui->menu_editing;
        ats_menu_item_t item = (ats_menu_item_t)idx;

        fill_rect(ctx, 4, ry, 306, 21, sel ? COL_CARD_HI : COL_CARD);
        if (sel) {
            fill_rect(ctx, 4, ry, 4, 21, editing ? COL_AMBER : COL_CYAN);
            draw_rect_frame(ctx, 4, ry, 306, 21, editing ? COL_AMBER : COL_CYAN);
        }

        bool is_chk = (item == ATS_MENU_WIFI || item == ATS_MENU_DNR || item == ATS_MENU_SPEAKER);
        if (is_chk) {
            bool checked = (item == ATS_MENU_WIFI)      ? ui->wifi_on :
                           (item == ATS_MENU_DNR)       ? ui->dnr_on :
                                                          ui->speaker_on;
            draw_checkbox(ctx, 10, ry + 4, checked, sel);
            draw_text(ctx, 28, ry + 6, ats_menu_item_label_pl(item), 1, sel ? COL_TEXT : COL_MUTED);
            fill_rect(ctx, 260, ry + 3, 44, 15, checked ? COL_GREEN : COL_OFF_PILL);
            draw_text_centered(ctx, 282, ry + 6, checked ? "WŁ" : "WYŁ", 1,
                               checked ? COL_BG : COL_TEXT);
        } else {
            uint16_t lbl_col = (item == ATS_MENU_ECZAS_TAB) ? COL_CYAN : (sel ? COL_TEXT : COL_MUTED);
            draw_text(ctx, 12, ry + 6, ats_menu_item_label_pl(item), 1, lbl_col);
            if (item == ATS_MENU_ECZAS_TAB) {
                draw_text_right(ctx, 304, ry + 6, "OTWÓRZ →", 1, COL_CYAN);
            } else if (item == ATS_MENU_MODE) {
                const char *mlbl = (ui->mode == ATS_MODE_ECZAS_SSB && !tel->patch_loaded)
                                       ? "e-CzasPL (brak patcha)"
                                       : ats_mode_label_pl(ui->mode);
                uint16_t mcol = (ui->mode == ATS_MODE_ECZAS_SSB && tel->patch_loaded)
                                    ? COL_CYAN : COL_AMBER;
                draw_text_right(ctx, 304, ry + 6, mlbl, 1, mcol);
            } else if (item == ATS_MENU_ROTATION) {
                draw_text_right(ctx, 304, ry + 6, ui->rotate_180 ? "180°" : "0°", 1,
                                sel ? COL_AMBER : COL_TEXT);
            } else if (item == ATS_MENU_ENCODER) {
                draw_text_right(ctx, 304, ry + 6, ui->enc_half_step ? "Półkrok" : "Pełny", 1,
                                sel ? COL_AMBER : COL_TEXT);
            } else if (item == ATS_MENU_BOOTLOADER) {
                draw_text_right(ctx, 304, ry + 6, "WEJDŹ →", 1, sel ? COL_AMBER : COL_MUTED);
            } else if (item == ATS_MENU_BACK) {
                draw_text_right(ctx, 304, ry + 6, "←", 1, sel ? COL_CYAN : COL_MUTED);
            } else {
                if (item == ATS_MENU_USB_MODE) {
                    snprintf(val_buf, sizeof(val_buf), "%s",
                             usb_mode_label_pl((eczas_usb_mode_t)(editing ? ui->usb_mode_sel : ui->usb_mode)));
                } else if (item == ATS_MENU_VOLUME) {
                    snprintf(val_buf, sizeof(val_buf), "%u/63", (unsigned)ui->volume);
                } else if (item == ATS_MENU_BFO) {
                    snprintf(val_buf, sizeof(val_buf), "%+d Hz", (int)ui->bfo_hz);
                } else if (item == ATS_MENU_LW_FREQ) {
                    snprintf(val_buf, sizeof(val_buf), "%u kHz", (unsigned)ui->lw_freq_khz);
                } else {
                    snprintf(val_buf, sizeof(val_buf), "%u%%", (unsigned)ui->backlight_pct);
                }
                if (editing) {
                    int vw = ats_font_measure_px(val_buf, 1) + 10;
                    fill_rect(ctx, 306 - vw, ry + 3, vw, 15, COL_AMBER);
                    draw_text_right(ctx, 301, ry + 6, val_buf, 1, COL_BG);
                } else {
                    draw_text_right(ctx, 304, ry + 6, val_buf, 1, sel ? COL_AMBER : COL_TEXT);
                }
            }
        }
    }

    draw_scrollbar(ctx, 26, 113, ui->menu_scroll, ATS_MENU_VISIBLE_ROWS, ATS_MENU_COUNT);

    fill_rect(ctx, 0, 144, ATS_LCD_W, 26, COL_HDR);
    fill_rect(ctx, 0, 144, ATS_LCD_W, 1, COL_BORDER);
    if (ui->menu_editing && ui->menu_cursor == (uint8_t)ATS_MENU_USB_MODE) {
        draw_text(ctx, 8, 152, "Tryb USB: Klik = zapis + restart USB", 1, COL_AMBER);
    } else if (ui->menu_editing) {
        draw_text(ctx, 8, 152, "EDYCJA: Obrót = zmiana | Klik = OK", 1, COL_AMBER);
    } else if (ui->wifi_on || tel->wifi_state != ATS_WIFI_OFF) {
        char net_line[64];
        format_wifi_summary(net_line, sizeof(net_line), ui, tel);
        uint16_t nc = tel->wifi_sync_window ? COL_CYAN :
                      (tel->wifi_state == ATS_WIFI_CONNECTED) ? COL_GREEN :
                      (tel->wifi_state == ATS_WIFI_AP ? COL_PURPLE : COL_AMBER);
        draw_text(ctx, 8, 152, net_line, 1, nc);
    } else {
        draw_text(ctx, 8, 152, "Klik: otwórz/zaznacz | Długi: powrót", 1, COL_MUTED);
    }
}

static void render_usb_reboot_overlay(strip_ctx_t *ctx, const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    char line[64];
    bool boot = (tel->usb_reboot == (uint8_t)ATS_USB_REBOOT_BOOTLOADER);
    uint16_t col = boot ? COL_AMBER : COL_CYAN;

    fill_rect(ctx, 14, 44, 292, 84, COL_CARD);
    draw_rect_frame(ctx, 14, 44, 292, 84, col);
    draw_rect_frame(ctx, 15, 45, 290, 82, col);
    if (boot) {
        draw_text_centered(ctx, ATS_LCD_W / 2, 52, "TRYB BOOTLOADER...", 2, col);
        draw_text_centered(ctx, ATS_LCD_W / 2, 80, "Wgraj firmware w Web Flasherze", 1, COL_TEXT);
        draw_text_centered(ctx, ATS_LCD_W / 2, 94, "port: USB JTAG/serial (303A:1001)", 1, COL_MUTED);
        draw_text_centered(ctx, ATS_LCD_W / 2, 110, "Wyjście: wyłącz i włącz zasilanie", 1, COL_MUTED);
    } else {
        const eczas_usb_mode_info_t *mi = usb_mode_info((eczas_usb_mode_t)ui->usb_mode);
        draw_text_centered(ctx, ATS_LCD_W / 2, 52, "ZMIANA TRYBU USB", 2, col);
        snprintf(line, sizeof(line), "Restart → %s", mi->label_pl);
        draw_text_centered(ctx, ATS_LCD_W / 2, 80, line, 1, COL_TEXT);
        snprintf(line, sizeof(line), "%s | PID 0x%04X", mi->profile, (unsigned)mi->pid);
        draw_text_centered(ctx, ATS_LCD_W / 2, 94, line, 1, COL_MUTED);
        draw_text_centered(ctx, ATS_LCD_W / 2, 110, "Komputer wykryje nowe urządzenie", 1, COL_MUTED);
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
    switch (ui->view) {
        case ATS_VIEW_RADIO:     render_radio_screen(&ctx, ui, tel); break;
        case ATS_VIEW_ANTENNA:   render_antenna_screen(&ctx, ui, tel); break;
        case ATS_VIEW_MENU:      render_menu_screen(&ctx, ui, tel); break;
        case ATS_VIEW_ECZAS_TAB: render_eczas_tab_screen(&ctx, ui, tel); break;
        case ATS_VIEW_CLOCK:
        default:                 render_clock_screen(&ctx, ui, tel); break;
    }
    if (tel->usb_reboot != (uint8_t)ATS_USB_REBOOT_NONE) {
        render_usb_reboot_overlay(&ctx, ui, tel);
    }
}
