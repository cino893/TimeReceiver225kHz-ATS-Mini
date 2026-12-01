#ifndef ECZAS_ATS_MINI_UI_H
#define ECZAS_ATS_MINI_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ATS_LCD_W               320
#define ATS_LCD_H               170
#define ATS_ENC_LONG_PRESS_MS   800u
#define ATS_ENC_DEBOUNCE_MS     25u

typedef enum {
    ATS_MODE_ECZAS_SSB = 0,  /* 224 kHz USB + BFO -> e-CzasPL 225 kHz atomic time */
    ATS_MODE_JEDYNKA_AM = 1, /* 225 kHz AM -> Polskie Radio Jedynka (no patch needed) */
    ATS_MODE_LW_TUNE = 2,    /* 153..279 kHz manual Longwave AM tuner */
    ATS_MODE_COUNT = 3
} ats_radio_mode_t;

typedef enum {
    ATS_PARAM_BFO = 0,
    ATS_PARAM_VOL = 1,
    ATS_PARAM_MODE = 2,
    ATS_PARAM_SPEAKER = 3,
    ATS_PARAM_BACKLIGHT = 4,
    ATS_PARAM_COUNT = 5
} ats_edit_param_t;

typedef enum {
    ATS_VIEW_CLOCK = 0,
    ATS_VIEW_DIAG = 1,
    ATS_VIEW_COUNT = 2
} ats_screen_view_t;

typedef enum {
    ATS_BTN_NONE = 0,
    ATS_BTN_SHORT = 1,
    ATS_BTN_LONG = 2
} ats_btn_event_t;

typedef struct {
    uint8_t prev_ab;
    int8_t accum;
    bool btn_raw_prev;
    bool btn_stable;
    uint32_t btn_debounce_ms;
    uint32_t btn_press_start_ms;
    bool long_fired;
} ats_encoder_t;

typedef struct {
    ats_radio_mode_t mode;
    ats_edit_param_t active_param;
    ats_screen_view_t view;
    uint16_t lw_freq_khz;    /* 153..279 kHz when mode == ATS_MODE_LW_TUNE */
    int16_t bfo_hz;          /* -16000..+16000, default +11 Hz */
    uint8_t volume;          /* 0..63, default 45 */
    bool speaker_on;         /* internal speaker amp (IO10); false = silent decode */
    uint8_t backlight_pct;   /* 10..100% */
    bool dirty_radio;        /* caller should push changes to SI4732/amp */
    bool dirty_backlight;    /* caller should update PWM backlight */
} ats_ui_state_t;

typedef struct {
    bool has_time;
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    bool is_cest;
    bool fix_ok;             /* true=FIX, false=SYNC/WAIT */
    bool frame_sync;
    float cnr_db;
    uint8_t rssi_dbuv;
    uint8_t snr_db;
    uint8_t adc_rms_pct;     /* 0..100% live audio activity on IO11 */
    uint16_t vbat_mv;
    bool usb_power;
    bool si4732_ok;
    bool patch_loaded;
    bool wifi_paused_adc;
    char panel_name[16];     /* e.g. "ST7789", "ST7789-HG", "GC9307" */
} ats_ui_telemetry_t;

/* Encoder quadrature + debounced short/long button state machine */
void ats_encoder_init(ats_encoder_t *enc, bool a_high, bool b_high, bool btn_pressed);
int8_t ats_encoder_update_quad(ats_encoder_t *enc, bool a_high, bool b_high);
ats_btn_event_t ats_encoder_update_btn(ats_encoder_t *enc, bool btn_pressed, uint32_t now_ms);

/* UI state machine */
void ats_ui_init(ats_ui_state_t *ui);
void ats_ui_on_rotate(ats_ui_state_t *ui, int8_t delta);
void ats_ui_on_button(ats_ui_state_t *ui, ats_btn_event_t ev);
uint16_t ats_ui_effective_freq_khz(const ats_ui_state_t *ui);
const char *ats_mode_name(ats_radio_mode_t mode);

/* Battery curve (3.20 V -> 0%, 4.18 V -> 100%) */
uint8_t ats_battery_mv_to_pct(uint16_t vbat_mv);

/* Pure-C RGB565 strip renderer (zero heap, zero ESP-IDF dependencies) */
void ats_ui_render_strip(const ats_ui_state_t *ui,
                         const ats_ui_telemetry_t *tel,
                         int y0,
                         int strip_h,
                         uint16_t *rgb565_buf,
                         bool swap_bytes);

/* Format ATS telemetry line for USB-Serial Web Monitor */
size_t ats_format_telemetry_line(char *out,
                                 size_t out_cap,
                                 const ats_ui_state_t *ui,
                                 const ats_ui_telemetry_t *tel);

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_ATS_MINI_UI_H */
