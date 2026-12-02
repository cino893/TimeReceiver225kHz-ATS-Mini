/*
 * ATS-Mini V4 web simulator parity harness.
 *
 * Runs the REAL firmware UI state machine (ats_mini_ui.c), font (ats_mini_font.c)
 * and RGB565 renderer (ats_mini_render.c) from a tiny text script on stdin and
 * dumps every rendered 320x170 frame as little-endian RGB565 so that
 * site/test_ats_sim.mjs can compare site/ats_sim.js against it pixel by pixel.
 *
 * Usage:
 *   sim_dump_frames <frames.bin> < script.txt   (state lines on stdout)
 *   sim_dump_frames --selfcheck                 (ctest: strip == full frame on all views)
 *
 * Script commands (one per line, '#' comments):
 *   reset                 ats_ui_init() + zeroed telemetry
 *   ui <field> <int>      set ats_ui_state_t field
 *   tel <field> <value>   set ats_ui_telemetry_t field (float / int / rest-of-line string)
 *   rotate <delta>        ats_ui_on_rotate()
 *   button <0|1|2>        ats_ui_on_button() (NONE / SHORT / LONG)
 *   take                  ats_ui_take_actions()
 *   render <name>         render frame, append to frames.bin, print "state <name> ..." line
 *   sched_init            ats_sync_sched_init()
 *   sched <user_on> <has_time> <min> <sec> <mono_s> <fix_seq> <fix_age_s>
 *                         ats_sync_sched_step(), print "sched ev=.. active=.. rem=.. by_clock=.."
 */
#include "ats_mini_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME_PX (ATS_LCD_W * ATS_LCD_H)
#define FIRMWARE_STRIP_H 17

static uint16_t s_full[FRAME_PX];
static uint16_t s_strips[FRAME_PX];
static uint16_t s_strip_buf[ATS_LCD_W * FIRMWARE_STRIP_H];

/* Render like ats_mini_lcd.c (17-row byte-swapped DMA strips) and as one full
 * native frame; both must be identical or the strip clipping is broken. */
static int render_checked(const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    memset(s_full, 0xA5, sizeof(s_full));
    ats_ui_render_strip(ui, tel, 0, ATS_LCD_H, s_full, false);
    for (int y = 0; y < ATS_LCD_H; y += FIRMWARE_STRIP_H) {
        int h = (y + FIRMWARE_STRIP_H <= ATS_LCD_H) ? FIRMWARE_STRIP_H : (ATS_LCD_H - y);
        memset(s_strip_buf, 0x5A, sizeof(s_strip_buf));
        ats_ui_render_strip(ui, tel, y, h, s_strip_buf, true);
        for (int i = 0; i < ATS_LCD_W * h; ++i) {
            uint16_t c = s_strip_buf[i];
            s_strips[(size_t)y * ATS_LCD_W + (size_t)i] = (uint16_t)((c >> 8) | (c << 8));
        }
    }
    int diff = 0;
    for (int i = 0; i < FRAME_PX; ++i) {
        if (s_full[i] != s_strips[i]) {
            diff++;
        }
    }
    return diff;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    size_t i = 0u;
    while (i + 1u < cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

#define SET_NUM(obj, fld)  if (strcmp(key, #fld) == 0) { (obj).fld = iv; return 0; }
#define SET_BOOL(obj, fld) if (strcmp(key, #fld) == 0) { (obj).fld = (iv != 0); return 0; }
#define SET_ENUM(obj, fld, type) if (strcmp(key, #fld) == 0) { (obj).fld = (type)iv; return 0; }

static int set_ui(ats_ui_state_t *ui, const char *key, const char *val)
{
    long iv = strtol(val, NULL, 0);
    SET_ENUM(*ui, mode, ats_radio_mode_t)
    SET_ENUM(*ui, view, ats_screen_view_t)
    SET_ENUM(*ui, prev_view, ats_screen_view_t)
    SET_NUM(*ui, menu_cursor)
    SET_NUM(*ui, menu_scroll)
    SET_NUM(*ui, eczas_cursor)
    SET_NUM(*ui, eczas_scroll)
    SET_BOOL(*ui, menu_editing)
    SET_BOOL(*ui, eczas_editing)
    SET_NUM(*ui, usb_mode)
    SET_NUM(*ui, usb_mode_sel)
    SET_NUM(*ui, lw_freq_khz)
    SET_NUM(*ui, bfo_hz)
    SET_NUM(*ui, volume)
    SET_BOOL(*ui, speaker_on)
    SET_NUM(*ui, backlight_pct)
    SET_BOOL(*ui, rotate_180)
    SET_BOOL(*ui, enc_half_step)
    SET_BOOL(*ui, wifi_on)
    SET_BOOL(*ui, dnr_on)
    SET_BOOL(*ui, usb_audio_on)
    SET_BOOL(*ui, dirty_radio)
    SET_BOOL(*ui, dirty_backlight)
    SET_BOOL(*ui, dirty_rotation)
    SET_NUM(*ui, pending_actions)
    return -1;
}

static int set_tel(ats_ui_telemetry_t *tel, const char *key, const char *val)
{
    long iv = strtol(val, NULL, 0);
    if (strcmp(key, "cnr_db") == 0) { tel->cnr_db = strtof(val, NULL); return 0; }
    if (strcmp(key, "f_if_hz") == 0) { tel->f_if_hz = strtof(val, NULL); return 0; }
    if (strcmp(key, "wifi_ip") == 0) { copy_str(tel->wifi_ip, sizeof(tel->wifi_ip), val); return 0; }
    if (strcmp(key, "wifi_ssid") == 0) { copy_str(tel->wifi_ssid, sizeof(tel->wifi_ssid), val); return 0; }
    if (strcmp(key, "panel_name") == 0) { copy_str(tel->panel_name, sizeof(tel->panel_name), val); return 0; }
    SET_BOOL(*tel, has_time)
    SET_NUM(*tel, year)
    SET_NUM(*tel, month)
    SET_NUM(*tel, day)
    SET_NUM(*tel, hour)
    SET_NUM(*tel, minute)
    SET_NUM(*tel, second)
    SET_BOOL(*tel, is_cest)
    SET_BOOL(*tel, fix_ok)
    SET_BOOL(*tel, frame_sync)
    SET_NUM(*tel, rssi_dbuv)
    SET_NUM(*tel, snr_db)
    SET_NUM(*tel, adc_rms_pct)
    SET_NUM(*tel, vbat_mv)
    SET_BOOL(*tel, usb_power)
    SET_BOOL(*tel, si4732_ok)
    SET_BOOL(*tel, patch_loaded)
    SET_BOOL(*tel, ssb_active)
    SET_BOOL(*tel, wifi_paused_adc)
    SET_ENUM(*tel, wifi_state, ats_wifi_state_t)
    SET_BOOL(*tel, ntp_active)
    SET_NUM(*tel, ntp_requests)
    SET_BOOL(*tel, wifi_sync_window)
    SET_NUM(*tel, wifi_sync_rem_s)
    SET_BOOL(*tel, wifi_sync_auto)
    SET_NUM(*tel, usb_reboot)
    return -1;
}

static void print_state(const char *name, const ats_ui_state_t *ui, uint32_t acts)
{
    printf("state %s mode=%d view=%d prev_view=%d menu_cursor=%u menu_scroll=%u eczas_cursor=%u "
           "eczas_scroll=%u menu_editing=%d eczas_editing=%d usb_mode=%u usb_mode_sel=%u "
           "lw_freq_khz=%u bfo_hz=%d volume=%u speaker_on=%d "
           "backlight_pct=%u rotate_180=%d enc_half_step=%d wifi_on=%d dnr_on=%d usb_audio_on=%d "
           "dirty_radio=%d dirty_backlight=%d dirty_rotation=%d pending_actions=%u acts=%u\n",
           name, (int)ui->mode, (int)ui->view, (int)ui->prev_view,
           (unsigned)ui->menu_cursor, (unsigned)ui->menu_scroll,
           (unsigned)ui->eczas_cursor, (unsigned)ui->eczas_scroll, ui->menu_editing ? 1 : 0,
           ui->eczas_editing ? 1 : 0, (unsigned)ui->usb_mode, (unsigned)ui->usb_mode_sel,
           (unsigned)ui->lw_freq_khz, (int)ui->bfo_hz, (unsigned)ui->volume, ui->speaker_on ? 1 : 0,
           (unsigned)ui->backlight_pct, ui->rotate_180 ? 1 : 0, ui->enc_half_step ? 1 : 0,
           ui->wifi_on ? 1 : 0, ui->dnr_on ? 1 : 0, ui->usb_audio_on ? 1 : 0,
           ui->dirty_radio ? 1 : 0, ui->dirty_backlight ? 1 : 0, ui->dirty_rotation ? 1 : 0,
           (unsigned)ui->pending_actions, (unsigned)acts);
}

static int selfcheck(void)
{
    ats_ui_state_t ui;
    ats_ui_telemetry_t tel;
    memset(&tel, 0, sizeof(tel));
    tel.has_time = true;
    tel.year = 2026u;
    tel.month = 12u;
    tel.day = 1u;
    tel.hour = 22u;
    tel.minute = 2u;
    tel.second = 24u;
    tel.fix_ok = true;
    tel.frame_sync = true;
    tel.cnr_db = 14.2f;
    tel.f_if_hz = 988.7f;
    tel.rssi_dbuv = 48u;
    tel.snr_db = 22u;
    tel.adc_rms_pct = 55u;
    tel.vbat_mv = 3950u;
    tel.si4732_ok = true;
    tel.patch_loaded = true;
    tel.ssb_active = true;
    copy_str(tel.panel_name, sizeof(tel.panel_name), "ST7789");
    int fails = 0;
    for (int v = 0; v < (int)ATS_VIEW_COUNT; ++v) {
        ats_ui_init(&ui);
        ui.mode = ATS_MODE_ECZAS_SSB;
        ui.view = (ats_screen_view_t)v;
        int diff = render_checked(&ui, &tel);
        int changes = 0;
        for (int i = 1; i < FRAME_PX; ++i) {
            if (s_full[i] != s_full[i - 1]) {
                changes++;
            }
        }
        printf("selfcheck view=%s strip_vs_full_diff=%d color_transitions=%d\n",
               ats_view_name((ats_screen_view_t)v), diff, changes);
        if (diff != 0 || changes < 500) {
            fails++;
        }
    }
    for (int r = (int)ATS_USB_REBOOT_MODE; r <= (int)ATS_USB_REBOOT_BOOTLOADER; ++r) {
        ats_ui_init(&ui);
        ui.usb_mode = 3u;
        tel.usb_reboot = (uint8_t)r;
        int diff = render_checked(&ui, &tel);
        printf("selfcheck usb_reboot=%d strip_vs_full_diff=%d\n", r, diff);
        if (diff != 0) {
            fails++;
        }
    }
    tel.usb_reboot = 0u;
    printf("selfcheck: %s\n", fails == 0 ? "ok" : "FAILED");
    return fails == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--selfcheck") == 0) {
        return selfcheck();
    }
    if (argc != 2) {
        fprintf(stderr, "usage: %s <frames.bin> < script.txt | %s --selfcheck\n", argv[0], argv[0]);
        return 2;
    }
    FILE *out = fopen(argv[1], "wb");
    if (out == NULL) {
        perror("fopen");
        return 2;
    }

    static ats_ui_state_t ui;
    static ats_ui_telemetry_t tel;
    static ats_sync_sched_t sched;
    ats_ui_init(&ui);
    ats_sync_sched_init(&sched);
    memset(&tel, 0, sizeof(tel));
    uint32_t acts = 0u;
    char line[512];
    int lineno = 0;
    int rc = 0;
    static uint8_t le[FRAME_PX * 2];

    while (fgets(line, sizeof(line), stdin) != NULL) {
        lineno++;
        size_t n = strlen(line);
        while (n > 0u && (line[n - 1u] == '\n' || line[n - 1u] == '\r')) {
            line[--n] = '\0';
        }
        if (n == 0u || line[0] == '#') {
            continue;
        }
        char *cmd = line;
        char *rest = strchr(line, ' ');
        if (rest != NULL) {
            *rest++ = '\0';
        } else {
            rest = line + n;
        }

        if (strcmp(cmd, "reset") == 0) {
            ats_ui_init(&ui);
            memset(&tel, 0, sizeof(tel));
            acts = 0u;
        } else if (strcmp(cmd, "ui") == 0 || strcmp(cmd, "tel") == 0) {
            char *key = rest;
            char *val = strchr(rest, ' ');
            if (val != NULL) {
                *val++ = '\0';
            } else {
                val = rest + strlen(rest);
            }
            int r = (cmd[0] == 'u') ? set_ui(&ui, key, val) : set_tel(&tel, key, val);
            if (r != 0) {
                fprintf(stderr, "line %d: unknown field %s.%s\n", lineno, cmd, key);
                rc = 2;
                break;
            }
        } else if (strcmp(cmd, "rotate") == 0) {
            acts |= ats_ui_on_rotate(&ui, (int8_t)strtol(rest, NULL, 0));
        } else if (strcmp(cmd, "button") == 0) {
            acts |= ats_ui_on_button(&ui, (ats_btn_event_t)strtol(rest, NULL, 0));
        } else if (strcmp(cmd, "take") == 0) {
            (void)ats_ui_take_actions(&ui);
        } else if (strcmp(cmd, "sched_init") == 0) {
            ats_sync_sched_init(&sched);
        } else if (strcmp(cmd, "sched") == 0) {
            unsigned long v[7] = {0};
            char *p = rest;
            for (int i = 0; i < 7; ++i) {
                v[i] = strtoul(p, &p, 0);
            }
            ats_sync_input_t in;
            memset(&in, 0, sizeof(in));
            in.wifi_user_on = v[0] != 0u;
            in.has_time = v[1] != 0u;
            in.minute = (uint8_t)v[2];
            in.second = (uint8_t)v[3];
            in.mono_s = (uint32_t)v[4];
            in.fix_seq = (uint32_t)v[5];
            in.fix_age_s = (uint32_t)v[6];
            ats_sync_event_t ev = ats_sync_sched_step(&sched, &in);
            printf("sched ev=%d active=%d rem=%u by_clock=%d\n", (int)ev, sched.active ? 1 : 0,
                   (unsigned)sched.rem_s, sched.by_clock ? 1 : 0);
        } else if (strcmp(cmd, "render") == 0) {
            int diff = render_checked(&ui, &tel);
            if (diff != 0) {
                fprintf(stderr, "render %s: %d px differ between 17-row strips and full frame\n", rest, diff);
                rc = 3;
            }
            for (int i = 0; i < FRAME_PX; ++i) {
                le[2 * i] = (uint8_t)(s_full[i] & 0xFFu);
                le[2 * i + 1] = (uint8_t)(s_full[i] >> 8);
            }
            if (fwrite(le, 1, sizeof(le), out) != sizeof(le)) {
                perror("fwrite");
                rc = 2;
                break;
            }
            print_state(rest, &ui, acts);
            acts = 0u;
        } else {
            fprintf(stderr, "line %d: unknown command '%s'\n", lineno, cmd);
            rc = 2;
            break;
        }
    }
    if (fclose(out) != 0) {
        rc = 2;
    }
    return rc;
}
