#ifndef ECZAS_ATS_MINI_UI_H
#define ECZAS_ATS_MINI_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ATS_LCD_W                320
#define ATS_LCD_H                170
#define ATS_ENC_LONG_PRESS_MS    650u
#define ATS_ENC_DEBOUNCE_MS      25u
#define ATS_BFO_UI_MIN_HZ        (-200)
#define ATS_BFO_UI_MAX_HZ        200
#define ATS_BFO_ANT_MIN_HZ       (-100)
#define ATS_BFO_ANT_MAX_HZ       100
#define ATS_BFO_UI_STEP_HZ       5
#define ATS_MENU_VISIBLE_ROWS    5
#define ATS_ECZAS_VISIBLE_ROWS   4

typedef enum {
    ATS_MODE_ECZAS_SSB = 0,  /* 224 kHz USB + BFO -> e-CzasPL 225 kHz atomic time */
    ATS_MODE_JEDYNKA_AM = 1, /* 225 kHz AM -> Polskie Radio Jedynka (no patch needed) */
    ATS_MODE_LW_TUNE = 2,    /* 153..279 kHz manual Longwave AM tuner */
    ATS_MODE_COUNT = 3
} ats_radio_mode_t;

typedef enum {
    ATS_VIEW_CLOCK = 0,      /* Ekran 1: Zegar Atomowy (domyślny) */
    ATS_VIEW_RADIO = 1,      /* Ekran 2: PR Jedynka 225 kHz AM + streaming */
    ATS_VIEW_ANTENNA = 2,    /* Ekran 3: Strojenie Anteny + diagnostyka IO11 */
    ATS_VIEW_MENU = 3,       /* Ekran 4: Menu Projektu */
    ATS_VIEW_ECZAS_TAB = 4,  /* Zakładka e-CzasPL: podgląd + checkboxy HTTP/DNR/Głośnik + Tryb USB */
    ATS_VIEW_LIVE_COUNT = 3,
    ATS_VIEW_COUNT = 5
} ats_screen_view_t;

typedef enum {
    ATS_MENU_ECZAS_TAB = 0,  /* Zakładka e-CzasPL -> */
    ATS_MENU_MODE = 1,       /* Tryb pracy */
    ATS_MENU_WIFI = 2,       /* Serwer HTTP + Wi-Fi (checkbox) */
    ATS_MENU_DNR = 3,        /* Filtr szumów USB (checkbox) */
    ATS_MENU_USB_MODE = 4,   /* Tryb USB: Monitor / Czas (NMEA) / Radio (Audio) / Radio+Czas */
    ATS_MENU_SPEAKER = 5,    /* Głośnik wewnętrzny (checkbox) */
    ATS_MENU_VOLUME = 6,     /* Głośność (0..63) */
    ATS_MENU_BFO = 7,        /* Strojenie BFO (-200..+200 Hz, krok 5 Hz) */
    ATS_MENU_LW_FREQ = 8,    /* Częstotliwość LW (153..279 kHz) */
    ATS_MENU_BACKLIGHT = 9,  /* Jasność ekranu (10..100%) */
    ATS_MENU_ROTATION = 10,  /* Obrót ekranu (0° / 180°) */
    ATS_MENU_ENCODER = 11,   /* Enkoder (Pełny / Półkrok) */
    ATS_MENU_BOOTLOADER = 12,/* Tryb wgrywania (BOOT): ROM USB download mode */
    ATS_MENU_BACK = 13,      /* Powrót */
    ATS_MENU_COUNT = 14
} ats_menu_item_t;

typedef enum {
    ATS_ECZAS_HTTP_WIFI = 0,     /* [ ] Serwer HTTP + Wi-Fi */
    ATS_ECZAS_DNR = 1,           /* [ ] Wycinanie szumów (DNR) */
    ATS_ECZAS_USB_MODE = 2,      /* • Tryb USB (edycja: obrót + klik) */
    ATS_ECZAS_SPEAKER = 3,       /* [x] Głośnik wewnętrzny */
    ATS_ECZAS_OPEN_CLOCK = 4,    /* -> Widok Zegara Atomowego */
    ATS_ECZAS_OPEN_ANTENNA = 5,  /* -> Strojenie Anteny 225 kHz */
    ATS_ECZAS_BACK = 6,          /* <- Powrót do Menu */
    ATS_ECZAS_TAB_COUNT = 7
} ats_eczas_tab_item_t;

typedef enum {
    ATS_WIFI_OFF = 0,
    ATS_WIFI_AP = 1,
    ATS_WIFI_CONNECTING = 2,
    ATS_WIFI_CONNECTED = 3
} ats_wifi_state_t;

typedef enum {
    ATS_BTN_NONE = 0,
    ATS_BTN_SHORT = 1,
    ATS_BTN_LONG = 2
} ats_btn_event_t;

/* Action flags emitted by UI interactions so hardware tasks apply real subsystems. */
typedef enum {
    ATS_ACT_NONE             = 0u,
    ATS_ACT_RADIO_APPLY      = (1u << 0),
    ATS_ACT_BACKLIGHT_APPLY  = (1u << 1),
    ATS_ACT_WIFI_TOGGLE      = (1u << 2),
    ATS_ACT_DNR_TOGGLE       = (1u << 3),
    ATS_ACT_USB_MODE_APPLY   = (1u << 4),
    ATS_ACT_MODE_CHANGED     = (1u << 5),
    ATS_ACT_SPEAKER_TOGGLE   = (1u << 6),
    ATS_ACT_ROTATION_APPLY   = (1u << 7),
    ATS_ACT_ENCODER_APPLY    = (1u << 8),
    ATS_ACT_BOOTLOADER       = (1u << 9)
} ats_ui_action_t;

/* Full-screen reboot notice while the board persists a new USB mode or enters
 * the ROM USB download bootloader. */
typedef enum {
    ATS_USB_REBOOT_NONE = 0,
    ATS_USB_REBOOT_MODE = 1,
    ATS_USB_REBOOT_BOOTLOADER = 2
} ats_usb_reboot_t;

typedef struct {
    uint8_t prev_ab;
    int8_t accum;
    bool half_step;          /* false=full-step (±4), true=half-step (±2) */
    bool btn_raw_prev;
    bool btn_stable;
    uint32_t btn_debounce_ms;
    uint32_t btn_press_start_ms;
    bool long_fired;
} ats_encoder_t;

typedef struct {
    ats_radio_mode_t mode;
    ats_screen_view_t view;
    ats_screen_view_t prev_view;
    uint8_t menu_cursor;
    uint8_t menu_scroll;
    uint8_t eczas_cursor;
    uint8_t eczas_scroll;
    bool menu_editing;
    bool eczas_editing;      /* Zakładka e-CzasPL: Tryb USB selection in progress */
    uint8_t usb_mode;        /* active eczas_usb_mode_t (NVS key "usb_mode", not in ats_mini_prefs_t) */
    uint8_t usb_mode_sel;    /* Tryb USB value shown while editing (applied on click) */
    uint16_t lw_freq_khz;    /* 153..279 kHz when mode == ATS_MODE_LW_TUNE */
    int16_t bfo_hz;          /* -200..+200 Hz in UI, default -11 Hz */
    uint8_t volume;          /* 0..63, default 45 */
    bool speaker_on;         /* internal speaker amp (IO10); default true in AM, false in e-CzasPL */
    uint8_t backlight_pct;   /* 10..100%, default 80 */
    bool rotate_180;         /* false = 0°, true = 180° LCD rotation */
    bool enc_half_step;      /* false = full-step (±4), true = half-step (±2) */
    bool wifi_on;            /* opt-in Wi-Fi + HTTP/WebRadio/NTP; default false */
    bool dnr_on;             /* opt-in DSP DNR (USB/PCM); default false */
    bool usb_audio_on;       /* opt-in Web Serial AUD stream (Monitor mode); default false */
    bool dirty_radio;        /* caller should push changes to SI4732/amp */
    bool dirty_backlight;    /* caller should update PWM backlight */
    bool dirty_rotation;     /* caller should update LCD MADCTL rotation */
    uint32_t pending_actions;/* accumulated ats_ui_action_t bitmask */
} ats_ui_state_t;

/* NVS persisted user radio/display preferences (opt-in Wi-Fi/DNR/USB are NEVER persisted!) */
#define ATS_PREFS_MAGIC    0x41545331u /* "ATS1" */
#define ATS_PREFS_VERSION  2u          /* v2: default BFO=-11 Hz + enc_half_step */

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t lw_freq_khz;
    int16_t  bfo_hz;
    uint8_t  mode;
    uint8_t  volume;
    uint8_t  speaker_on;
    uint8_t  backlight_pct;
    uint8_t  rotate_180;
    uint8_t  enc_half_step;
    uint32_t crc32;
} ats_mini_prefs_t;

typedef struct {
    bool has_time;
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    bool is_cest;
    bool fix_ok;             /* true=SYNCHR., false=ODBIÓR/SZUKAM */
    bool frame_sync;
    float cnr_db;
    float f_if_hz;           /* Measured demodulator IF frequency (Hz), 0 if unavailable */
    uint8_t rssi_dbuv;
    uint8_t snr_db;
    uint8_t adc_rms_pct;     /* 0..100% live audio activity on IO11 */
    uint16_t vbat_mv;
    bool usb_power;
    bool si4732_ok;
    bool patch_loaded;
    bool ssb_active;         /* SI4732 actually running the SSB patch (224 kHz USB) */
    bool wifi_paused_adc;
    ats_wifi_state_t wifi_state;
    char wifi_ip[20];        /* e.g. "192.168.1.42" or "192.168.4.1" */
    char wifi_ssid[33];      /* e.g. "eczas-ats-mini-serwer" (SoftAP) */
    bool ntp_active;
    uint32_t ntp_requests;
    char panel_name[16];     /* e.g. "ST7789", "ST7789-HG", "GC9307" */
    bool wifi_sync_window;   /* xx:57..xx:00 time-listen window: Wi-Fi paused, ADC2 (IO11) listening */
    uint16_t wifi_sync_rem_s;/* seconds until Wi-Fi + HTTP/NTP resume (180..0) */
    bool wifi_sync_auto;     /* user Wi-Fi ON -> hourly auto time-listen scheduler armed */
    uint8_t usb_reboot;      /* ats_usb_reboot_t: LCD notice before esp_restart() */
} ats_ui_telemetry_t;

/* Automatic hourly e-CzasPL time-listen window for ATS-Mini V4 (ADC2/IO11 and
 * Wi-Fi are mutually exclusive on ESP32-S3). While the user keeps Wi-Fi ON, the
 * Wi-Fi + HTTP/NTP server pauses at xx:57:00 and resumes on the first new
 * verified e-CzasPL fix or at xx:00:00 (never more than 180 s off). Without a
 * time base, a 180 s window opens after 57 min of continuous Wi-Fi runtime. */
#define ATS_SYNC_WIN_START_MIN   57u
#define ATS_SYNC_WIN_DUR_S       180u
#define ATS_SYNC_UNSYNCED_RUN_S  3420u
#define ATS_SYNC_FRESH_FIX_S     180u
#define ATS_SYNC_MIN_ENTRY_S     15u  /* no xx:59:5x micro-window: too short to decode a frame */
#define ATS_SYNC_FIX_AGE_NONE    0xFFFFFFFFu

/* Default DHCP hostname (option 12) and SoftAP SSID of the ATS-Mini V4 */
#define ATS_DEFAULT_HOSTNAME     "eczas-ats-mini-serwer"

typedef enum {
    ATS_SYNC_EV_NONE = 0,
    ATS_SYNC_EV_ENTER = 1,        /* stop Wi-Fi + HTTP/NTP, resume ADC2 (IO11) */
    ATS_SYNC_EV_EXIT_FIX = 2,     /* new verified fix -> restart Wi-Fi + HTTP/NTP */
    ATS_SYNC_EV_EXIT_TIMEOUT = 3, /* xx:00:00 / 180 s budget -> restart Wi-Fi + HTTP/NTP */
    ATS_SYNC_EV_CANCEL = 4        /* user switched Wi-Fi OFF during the window */
} ats_sync_event_t;

typedef struct {
    bool wifi_user_on;       /* [✓] Serwer HTTP + Wi-Fi */
    bool has_time;
    uint8_t minute;          /* local == UTC minute/second (whole-hour offsets) */
    uint8_t second;
    uint32_t mono_s;         /* monotonic uptime seconds */
    uint32_t fix_seq;        /* changes on every verified e-CzasPL fix (0 = never) */
    uint32_t fix_age_s;      /* seconds since last verified fix (ATS_SYNC_FIX_AGE_NONE = never) */
} ats_sync_input_t;

typedef struct {
    bool active;
    bool by_clock;           /* window opened from the xx:57 slot (vs. 57-min unsynced fallback) */
    bool prev_user_on;
    uint16_t budget_s;
    uint16_t rem_s;
    uint32_t start_mono_s;
    uint32_t run_since_mono_s;
    uint32_t seq_at_start;
    uint32_t slot_end_mono_s;    /* xx:00:00 of the running window's slot (mono time) */
    uint32_t slot_done_until_s;  /* current xx:57..xx:59 slot already served until this mono time */
} ats_sync_sched_t;

void ats_sync_sched_init(ats_sync_sched_t *s);
ats_sync_event_t ats_sync_sched_step(ats_sync_sched_t *s, const ats_sync_input_t *in);
/* Abort an active window without an exit event (explicit WIFI ON/SET from USB). */
void ats_sync_sched_abort(ats_sync_sched_t *s, uint32_t mono_s);

/* Encoder quadrature + debounced short/long button state machine */
void ats_encoder_init(ats_encoder_t *enc, bool a_high, bool b_high, bool btn_pressed);
int8_t ats_encoder_update_quad(ats_encoder_t *enc, bool a_high, bool b_high);
ats_btn_event_t ats_encoder_update_btn(ats_encoder_t *enc, bool btn_pressed, uint32_t now_ms);

/* UI state machine (returns newly emitted ats_ui_action_t bitmask) */
void ats_ui_init(ats_ui_state_t *ui);
uint32_t ats_ui_on_rotate(ats_ui_state_t *ui, int8_t delta);
uint32_t ats_ui_on_button(ats_ui_state_t *ui, ats_btn_event_t ev);
uint32_t ats_ui_take_actions(ats_ui_state_t *ui);
uint16_t ats_ui_effective_freq_khz(const ats_ui_state_t *ui);
/* Frequency the SI4732 is really tuned to: e-CzasPL mode without an active
 * SSB patch falls back to 225 kHz AM (never 224 kHz in AM). */
uint16_t ats_ui_tuned_freq_khz(const ats_ui_state_t *ui, bool ssb_active);

/* Host-testable NVS preference serialization/validation (never modifies wifi/dnr/usb_audio) */
void ats_prefs_from_ui(const ats_ui_state_t *ui, ats_mini_prefs_t *out);
bool ats_prefs_apply_to_ui(const ats_mini_prefs_t *prefs, ats_ui_state_t *ui);

/* Telemetry & Polish display labels */
const char *ats_mode_name(ats_radio_mode_t mode);      /* "eczas", "am", "lw" */
const char *ats_mode_label_pl(ats_radio_mode_t mode);  /* Polish LCD label */
const char *ats_view_name(ats_screen_view_t view);     /* "clock", "radio", "antenna", "menu", "eczas" */
const char *ats_menu_item_label_pl(ats_menu_item_t item);
const char *ats_eczas_tab_label_pl(ats_eczas_tab_item_t item);

/* Sakamoto Gregorian weekday helper (0=Niedziela .. 6=Sobota) */
uint8_t ats_weekday_from_ymd(uint16_t year, uint8_t month, uint8_t day);
const char *ats_polish_weekday(uint16_t year, uint8_t month, uint8_t day);

/* Battery curve (3.20 V -> 0%, 4.18 V -> 100%) */
uint8_t ats_battery_mv_to_pct(uint16_t vbat_mv);

/* Pure-C 5:1 baseband audio decimator (40 kS/s -> 8 kS/s) + optional impulse DNR
 * for ATS-Mini V4 opt-in USB audio / WebRadio path. */
typedef struct {
    int32_t dc_q8;
    int32_t acc;
    int32_t dnr_env;
    uint8_t count;
} ats_audio_decim_t;

void ats_audio_decim_init(ats_audio_decim_t *st);
bool ats_audio_decim_push(ats_audio_decim_t *st, int16_t raw_adc, bool dnr_on, int16_t *pcm_out);
/* Direct 1:1 8 kS/s audio conditioner (DC removal + optional impulse DNR) for ATS-Mini V4. */
int16_t ats_audio_process_8k_sample(ats_audio_decim_t *st, int16_t raw_adc, bool dnr_on);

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
