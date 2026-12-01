#include "ats_mini_board.h"
#include "ats_mini_lcd.h"
#include "ats_mini_si4732.h"
#include "hal_esp32.h"

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ats_board";

/* NVS namespaces for optional user SSB patch and persisted radio/display prefs */
#define PATCH_NVS_NS       "ssb_patch"
#define PREFS_NVS_NS       "ats_cfg"
#define PREFS_NVS_KEY      "prefs"
#define PREFS_DEBOUNCE_MS  3000u

static SemaphoreHandle_t s_lock;
static ats_ui_state_t s_ui;
static ats_ui_telemetry_t s_tel;
static ats_encoder_t s_enc;
static adc_oneshot_unit_handle_t s_adc1;

/* Patch buffer (loaded from NVS or streamed via Web Serial PATCH commands) */
static uint8_t s_patch_buf[SI4732_MAX_PATCH_BYTES];
static size_t s_patch_len;
static bool s_patch_rx_active;
static size_t s_patch_rx_expected;
static size_t s_patch_rx_pos;
static uint32_t s_patch_rx_crc;

static uint32_t s_adc_rms_atomic;
static bool s_ui_redraw_req = true;
static bool s_prefs_dirty;
static uint32_t s_prefs_dirty_since_ms;
static ats_board_ctrl_req_t s_ctrl_req;

static void prefs_mark_dirty_locked(void)
{
    s_prefs_dirty = true;
    s_prefs_dirty_since_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static bool prefs_load_from_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(PREFS_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    ats_mini_prefs_t prefs;
    size_t len = sizeof(prefs);
    bool ok = (nvs_get_blob(h, PREFS_NVS_KEY, &prefs, &len) == ESP_OK) &&
              (len == sizeof(prefs)) &&
              ats_prefs_apply_to_ui(&prefs, &s_ui);
    nvs_close(h);
    if (ok) {
        ESP_LOGI(TAG, "Loaded NVS prefs (mode=%s freq=%u bfo=%d vol=%u spk=%d bl=%u rot=%u)",
                 ats_mode_name(s_ui.mode), (unsigned)s_ui.lw_freq_khz, (int)s_ui.bfo_hz,
                 (unsigned)s_ui.volume, s_ui.speaker_on ? 1 : 0,
                 (unsigned)s_ui.backlight_pct, s_ui.rotate_180 ? 180u : 0u);
    }
    return ok;
}

static bool prefs_save_to_nvs(const ats_ui_state_t *ui)
{
    ats_mini_prefs_t prefs;
    ats_prefs_from_ui(ui, &prefs);
    nvs_handle_t h;
    if (nvs_open(PREFS_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = (nvs_set_blob(h, PREFS_NVS_KEY, &prefs, sizeof(prefs)) == ESP_OK) &&
              (nvs_commit(h) == ESP_OK);
    nvs_close(h);
    if (ok) {
        ESP_LOGI(TAG, "Saved NVS prefs (vol=%u bfo=%d bl=%u rot=%u)",
                 (unsigned)prefs.volume, (int)prefs.bfo_hz,
                 (unsigned)prefs.backlight_pct, prefs.rotate_180 ? 180u : 0u);
    }
    return ok;
}

static void prefs_clear_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(PREFS_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_erase_all(h);
        (void)nvs_commit(h);
        nvs_close(h);
    }
}

static void patch_load_from_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(PATCH_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t len = sizeof(s_patch_buf);
    uint32_t crc = 0u;
    if (nvs_get_blob(h, "blob", s_patch_buf, &len) == ESP_OK &&
        nvs_get_u32(h, "crc32", &crc) == ESP_OK &&
        si4732_patch_validate(s_patch_buf, len, crc, true)) {
        s_patch_len = len;
        ESP_LOGI(TAG, "Loaded user SSB patch from NVS (%u bytes, crc=0x%08lx)",
                 (unsigned)len, (unsigned long)crc);
    } else {
        s_patch_len = 0u;
    }
    nvs_close(h);
}

static bool patch_save_to_nvs(const uint8_t *buf, size_t len, uint32_t crc)
{
    nvs_handle_t h;
    if (nvs_open(PATCH_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = (nvs_set_blob(h, "blob", buf, len) == ESP_OK) &&
              (nvs_set_u32(h, "crc32", crc) == ESP_OK) &&
              (nvs_commit(h) == ESP_OK);
    nvs_close(h);
    return ok;
}

static void patch_clear_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(PATCH_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        (void)nvs_erase_all(h);
        (void)nvs_commit(h);
        nvs_close(h);
    }
    s_patch_len = 0u;
}

static void encoder_gpio_init(void)
{
    const gpio_num_t pins[3] = {
        (gpio_num_t)ATS_PIN_ENC_A,
        (gpio_num_t)ATS_PIN_ENC_B,
        (gpio_num_t)ATS_PIN_ENC_SW,
    };
    for (int i = 0; i < 3; ++i) {
        gpio_config_t io;
        memset(&io, 0, sizeof(io));
        io.pin_bit_mask = 1ULL << (unsigned)pins[i];
        io.mode = GPIO_MODE_INPUT;
        io.pull_up_en = GPIO_PULLUP_ENABLE;
        (void)gpio_config(&io);
    }
    ats_encoder_init(&s_enc,
                     gpio_get_level((gpio_num_t)ATS_PIN_ENC_A) != 0,
                     gpio_get_level((gpio_num_t)ATS_PIN_ENC_B) != 0,
                     gpio_get_level((gpio_num_t)ATS_PIN_ENC_SW) == 0);
}

static void vbat_adc_init(void)
{
    adc_oneshot_unit_init_cfg_t ucfg;
    memset(&ucfg, 0, sizeof(ucfg));
    ucfg.unit_id = ADC_UNIT_1;
    if (adc_oneshot_new_unit(&ucfg, &s_adc1) != ESP_OK) {
        s_adc1 = NULL;
        return;
    }
    adc_oneshot_chan_cfg_t ccfg;
    memset(&ccfg, 0, sizeof(ccfg));
    ccfg.atten = ADC_ATTEN_DB_12;
    ccfg.bitwidth = ADC_BITWIDTH_12;
    (void)adc_oneshot_config_channel(s_adc1, ADC_CHANNEL_3, &ccfg);
}

static void vbat_sample(uint16_t *mv_out, bool *usb_out)
{
    if (!s_adc1) {
        return;
    }
    int sum = 0;
    for (int i = 0; i < 8; ++i) {
        int raw = 0;
        if (adc_oneshot_read(s_adc1, ADC_CHANNEL_3, &raw) == ESP_OK) {
            sum += raw;
        }
    }
    /* Verified ATS-Mini V4 Battery.cpp factor: 1.702 mV/count */
    uint32_t mv = (uint32_t)(((sum / 8) * 1702) / 1000);
    if (mv_out) *mv_out = (uint16_t)mv;
    if (usb_out) *usb_out = (mv > 4300u);
}

static bool is_cest_eu(int year, int month, int day, int utc_hour)
{
    if (month < 3 || month > 10) return false;
    if (month > 3 && month < 10) return true;
    /* Last Sunday of March / October (Sakamoto's weekday formula) */
    int y = year;
    int m = month;
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    int w31 = (y + y / 4 - y / 100 + y / 400 + t[m - 1] + 31) % 7;
    int last_sun = 31 - w31;
    if (month == 3) {
        return (day > last_sun) || (day == last_sun && utc_hour >= 1);
    }
    return (day < last_sun) || (day == last_sun && utc_hour < 1);
}

void ats_mini_update_adc_rms(uint8_t rms_pct)
{
    __atomic_store_n(&s_adc_rms_atomic, (uint32_t)rms_pct, __ATOMIC_RELAXED);
}

void ats_mini_set_wifi_paused(bool paused)
{
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_tel.wifi_paused_adc = paused;
        s_ui_redraw_req = true;
        xSemaphoreGive(s_lock);
    }
}

bool ats_mini_poll_ctrl_req(ats_board_ctrl_req_t *out)
{
    if (!out || !s_lock) return false;
    memset(out, 0, sizeof(*out));
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    bool any = s_ctrl_req.has_wifi_req || s_ctrl_req.has_dnr_req || s_ctrl_req.has_usb_audio_req;
    if (any) {
        *out = s_ctrl_req;
        memset(&s_ctrl_req, 0, sizeof(s_ctrl_req));
    }
    xSemaphoreGive(s_lock);
    return any;
}

void ats_mini_sync_system_state(ats_wifi_state_t wifi_state,
                                const char *ip,
                                const char *ssid,
                                bool ntp_active,
                                uint32_t ntp_requests,
                                bool wifi_on,
                                bool dnr_on,
                                bool usb_audio_on)
{
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) return;

    bool changed = (s_tel.wifi_state != wifi_state) ||
                   (s_tel.ntp_active != ntp_active);
    s_tel.wifi_state = wifi_state;
    s_tel.ntp_active = ntp_active;
    s_tel.ntp_requests = ntp_requests;
    if (ip != NULL && strncmp(s_tel.wifi_ip, ip, sizeof(s_tel.wifi_ip)) != 0) {
        size_t i = 0u;
        while (i + 1u < sizeof(s_tel.wifi_ip) && ip[i] != '\0') { s_tel.wifi_ip[i] = ip[i]; i++; }
        s_tel.wifi_ip[i] = '\0';
        changed = true;
    }
    if (ssid != NULL && strncmp(s_tel.wifi_ssid, ssid, sizeof(s_tel.wifi_ssid)) != 0) {
        size_t i = 0u;
        while (i + 1u < sizeof(s_tel.wifi_ssid) && ssid[i] != '\0') { s_tel.wifi_ssid[i] = ssid[i]; i++; }
        s_tel.wifi_ssid[i] = '\0';
        changed = true;
    }
    /* Keep encoder menu switches synced with external USB-Serial / Web Monitor commands,
     * unless an encoder-originated toggle request is still pending consumption. */
    if (!s_ctrl_req.has_wifi_req && s_ui.wifi_on != wifi_on) {
        s_ui.wifi_on = wifi_on;
        changed = true;
    }
    if (!s_ctrl_req.has_dnr_req && s_ui.dnr_on != dnr_on) {
        s_ui.dnr_on = dnr_on;
        changed = true;
    }
    if (!s_ctrl_req.has_usb_audio_req && s_ui.usb_audio_on != usb_audio_on) {
        s_ui.usb_audio_on = usb_audio_on;
        changed = true;
    }
    if (changed) {
        s_ui_redraw_req = true;
    }
    xSemaphoreGive(s_lock);
}

static void unix_to_ymdhms(int64_t sec, int *year, int *month, int *day,
                           int *hour, int *minute, int *second)
{
    int64_t days = sec / 86400LL;
    int64_t rem = sec % 86400LL;
    if (rem < 0) {
        rem += 86400LL;
        days -= 1;
    }
    *hour = (int)(rem / 3600LL);
    *minute = (int)((rem % 3600LL) / 60LL);
    *second = (int)(rem % 60LL);

    /* Howard Hinnant civil-from-days algorithm (exact proleptic Gregorian) */
    int64_t z = days + 719468LL;
    int64_t era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    uint32_t doe = (uint32_t)(z - era * 146097LL);
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int64_t y = (int64_t)yoe + era * 400LL;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp = (5u * doy + 2u) / 153u;
    uint32_t d = doy - (153u * mp + 2u) / 5u + 1u;
    uint32_t m = mp < 10u ? mp + 3u : mp - 9u;
    if (m <= 2u) {
        y += 1;
    }
    *year = (int)y;
    *month = (int)m;
    *day = (int)d;
}

void ats_mini_update_time(int64_t posix_us, bool has_fix, bool frame_sync, float cnr_db)
{
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) return;
    s_tel.fix_ok = has_fix;
    s_tel.frame_sync = frame_sync;
    s_tel.cnr_db = cnr_db;
    if (posix_us > 1700000000000000LL) {
        int64_t sec = posix_us / 1000000LL;
        int uy = 0, um = 0, ud = 0, uh = 0, umin = 0, usec = 0;
        unix_to_ymdhms(sec, &uy, &um, &ud, &uh, &umin, &usec);
        bool cest = is_cest_eu(uy, um, ud, uh);
        int ly = 0, lm = 0, ld = 0, lh = 0, lmin = 0, lsec = 0;
        unix_to_ymdhms(sec + (cest ? 7200LL : 3600LL), &ly, &lm, &ld, &lh, &lmin, &lsec);
        s_tel.has_time = true;
        s_tel.year = (uint16_t)ly;
        s_tel.month = (uint8_t)lm;
        s_tel.day = (uint8_t)ld;
        s_tel.hour = (uint8_t)lh;
        s_tel.minute = (uint8_t)lmin;
        s_tel.second = (uint8_t)lsec;
        s_tel.is_cest = cest;
    } else {
        s_tel.has_time = false;
    }
    xSemaphoreGive(s_lock);
}

void ats_mini_emit_telemetry(void)
{
    ats_ui_state_t ui;
    ats_ui_telemetry_t tel;
    char line[256];
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) return;
    ui = s_ui;
    tel = s_tel;
    xSemaphoreGive(s_lock);
    tel.adc_rms_pct = (uint8_t)__atomic_load_n(&s_adc_rms_atomic, __ATOMIC_RELAXED);
    size_t n = ats_format_telemetry_line(line, sizeof(line) - 2u, &ui, &tel);
    if (n > 0u) {
        line[n] = '\n';
        line[n + 1u] = '\0';
        (void)eczas_hal_diag_write_line(line);
    }
}

static bool ci_prefix(const char *s, const char *pfx)
{
    while (*pfx) {
        if (toupper((unsigned char)*s) != toupper((unsigned char)*pfx)) {
            return false;
        }
        ++s;
        ++pfx;
    }
    return true;
}

static void handle_patch_cmd(const char *args)
{
    char msg[128];
    if (ci_prefix(args, "STATUS")) {
        snprintf(msg, sizeof(msg), "PATCH status loaded=%d bytes=%u\n",
                 s_patch_len > 0u ? 1 : 0, (unsigned)s_patch_len);
        (void)eczas_hal_diag_write_line(msg);
        return;
    }
    if (ci_prefix(args, "CLEAR")) {
        patch_clear_nvs();
        s_tel.patch_loaded = false;
        if (s_ui.mode == ATS_MODE_ECZAS_SSB) {
            s_ui.mode = ATS_MODE_JEDYNKA_AM;
        }
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        (void)eczas_hal_diag_write_line("PATCH ok cleared\n");
        return;
    }
    if (ci_prefix(args, "BEGIN ")) {
        unsigned long len = 0ul;
        unsigned long crc = 0ul;
        if (sscanf(args + 6, "%lu %lx", &len, &crc) == 2 &&
            len >= SI4732_PATCH_CHUNK_BYTES && len <= SI4732_MAX_PATCH_BYTES &&
            (len % SI4732_PATCH_CHUNK_BYTES) == 0u) {
            s_patch_rx_active = true;
            s_patch_rx_expected = (size_t)len;
            s_patch_rx_pos = 0u;
            s_patch_rx_crc = (uint32_t)crc;
            (void)eczas_hal_diag_write_line("PATCH ok begin\n");
        } else {
            (void)eczas_hal_diag_write_line("PATCH err bad_begin\n");
        }
        return;
    }
    if (ci_prefix(args, "DATA ")) {
        if (!s_patch_rx_active) {
            (void)eczas_hal_diag_write_line("PATCH err not_started\n");
            return;
        }
        size_t rem = s_patch_rx_expected - s_patch_rx_pos;
        int n = si4732_hex_decode(args + 5, s_patch_buf + s_patch_rx_pos, rem);
        if (n <= 0) {
            s_patch_rx_active = false;
            (void)eczas_hal_diag_write_line("PATCH err bad_hex\n");
            return;
        }
        s_patch_rx_pos += (size_t)n;
        snprintf(msg, sizeof(msg), "PATCH ok rx=%u/%u\n",
                 (unsigned)s_patch_rx_pos, (unsigned)s_patch_rx_expected);
        (void)eczas_hal_diag_write_line(msg);
        return;
    }
    if (ci_prefix(args, "END")) {
        if (!s_patch_rx_active || s_patch_rx_pos != s_patch_rx_expected) {
            s_patch_rx_active = false;
            (void)eczas_hal_diag_write_line("PATCH err len_mismatch\n");
            return;
        }
        s_patch_rx_active = false;
        if (!si4732_patch_validate(s_patch_buf, s_patch_rx_pos, s_patch_rx_crc, true)) {
            (void)eczas_hal_diag_write_line("PATCH err crc_or_format\n");
            return;
        }
        if (!patch_save_to_nvs(s_patch_buf, s_patch_rx_pos, s_patch_rx_crc)) {
            (void)eczas_hal_diag_write_line("PATCH err nvs_write\n");
            return;
        }
        s_patch_len = s_patch_rx_pos;
        s_tel.patch_loaded = true;
        s_ui.mode = ATS_MODE_ECZAS_SSB;
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        (void)eczas_hal_diag_write_line("PATCH ok saved_and_active\n");
        return;
    }
}

static void handle_rot_cmd_locked(const char *arg)
{
    while (*arg == ' ' || *arg == '\t') {
        ++arg;
    }
    if (strncmp(arg, "180", 3) == 0 && (arg[3] == '\0' || isspace((unsigned char)arg[3]))) {
        s_ui.rotate_180 = true;
    } else if (arg[0] == '0' && (arg[1] == '\0' || isspace((unsigned char)arg[1]))) {
        s_ui.rotate_180 = false;
    } else {
        return;
    }
    s_ui.dirty_rotation = true;
    s_ui_redraw_req = true;
    prefs_mark_dirty_locked();
}

static void handle_cfg_reset_locked(void)
{
    bool keep_wifi = s_ui.wifi_on;
    bool keep_dnr = s_ui.dnr_on;
    bool keep_usb = s_ui.usb_audio_on;
    prefs_clear_nvs();
    ats_ui_init(&s_ui);
    if (s_patch_len > 0u) {
        s_ui.mode = ATS_MODE_ECZAS_SSB;
    }
    s_ui.wifi_on = keep_wifi;
    s_ui.dnr_on = keep_dnr;
    s_ui.usb_audio_on = keep_usb;
    s_prefs_dirty = false;
    s_ui_redraw_req = true;
    (void)eczas_hal_diag_write_line("CFG ok reset\n");
}

int ats_mini_handle_cmd(const char *raw_line)
{
    if (!raw_line || !s_lock) {
        return 0;
    }
    while (*raw_line == ' ' || *raw_line == '\t') {
        ++raw_line;
    }
    if (ci_prefix(raw_line, "ATS")) {
        ats_mini_emit_telemetry();
        return 1;
    }
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        return 0;
    }
    int handled = 0;
    if (ci_prefix(raw_line, "PATCH ")) {
        handle_patch_cmd(raw_line + 6);
        handled = 1;
    } else if (ci_prefix(raw_line, "CFG RESET")) {
        handle_cfg_reset_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "ROT ")) {
        handle_rot_cmd_locked(raw_line + 4);
        handled = 1;
    } else if (ci_prefix(raw_line, "RADIO MODE ")) {
        const char *m = raw_line + 11;
        if (ci_prefix(m, "SSB") || ci_prefix(m, "ECZAS")) s_ui.mode = ATS_MODE_ECZAS_SSB;
        else if (ci_prefix(m, "AM")) s_ui.mode = ATS_MODE_JEDYNKA_AM;
        else if (ci_prefix(m, "LW")) s_ui.mode = ATS_MODE_LW_TUNE;
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "RADIO ECZAS")) {
        s_ui.mode = ATS_MODE_ECZAS_SSB;
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "RADIO AM")) {
        s_ui.mode = ATS_MODE_JEDYNKA_AM;
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "RADIO LW ")) {
        int f = atoi(raw_line + 9);
        if (f >= 153 && f <= 279) {
            s_ui.lw_freq_khz = (uint16_t)f;
        }
        s_ui.mode = ATS_MODE_LW_TUNE;
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "RADIO FREQ ")) {
        int f = atoi(raw_line + 11);
        if (f >= 153 && f <= 279) {
            s_ui.lw_freq_khz = (uint16_t)f;
            s_ui.mode = ATS_MODE_LW_TUNE;
            s_ui.dirty_radio = true;
            s_ui_redraw_req = true;
            prefs_mark_dirty_locked();
        }
        handled = 1;
    } else if (ci_prefix(raw_line, "BFO ")) {
        int b = atoi(raw_line + 4);
        if (b < SI4732_BFO_MIN_HZ) b = SI4732_BFO_MIN_HZ;
        if (b > SI4732_BFO_MAX_HZ) b = SI4732_BFO_MAX_HZ;
        s_ui.bfo_hz = (int16_t)b;
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "VOL ")) {
        int v = atoi(raw_line + 4);
        if (v < 0) v = 0;
        if (v > (int)SI4732_VOL_MAX) v = (int)SI4732_VOL_MAX;
        s_ui.volume = (uint8_t)v;
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "SPK ")) {
        s_ui.speaker_on = ci_prefix(raw_line + 4, "ON") || raw_line[4] == '1';
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "BL ")) {
        int bl = atoi(raw_line + 3);
        if (bl < 10) bl = 10;
        if (bl > 100) bl = 100;
        s_ui.backlight_pct = (uint8_t)bl;
        s_ui.dirty_backlight = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "VIEW ")) {
        const char *v = raw_line + 5;
        if (ci_prefix(v, "RADIO")) {
            s_ui.view = ATS_VIEW_RADIO;
            s_ui.prev_view = ATS_VIEW_RADIO;
        } else if (ci_prefix(v, "ANT") || ci_prefix(v, "DIAG")) {
            s_ui.view = ATS_VIEW_ANTENNA;
            s_ui.prev_view = ATS_VIEW_ANTENNA;
        } else if (ci_prefix(v, "ECZAS")) {
            s_ui.view = ATS_VIEW_ECZAS_TAB;
        } else if (ci_prefix(v, "MENU")) {
            s_ui.view = ATS_VIEW_MENU;
            s_ui.menu_editing = false;
        } else {
            s_ui.view = ATS_VIEW_CLOCK;
            s_ui.prev_view = ATS_VIEW_CLOCK;
        }
        s_ui_redraw_req = true;
        handled = 1;
    }
    xSemaphoreGive(s_lock);
    if (handled) {
        ats_mini_emit_telemetry();
    }
    return handled;
}

static void ats_ui_task(void *arg)
{
    (void)arg;
    uint32_t last_lcd_ms = 0u;
    uint32_t last_rsq_ms = 0u;
    uint32_t last_bat_ms = 0u;
    uint32_t last_tel_ms = 0u;

    for (;;) {
        uint32_t now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        int8_t rot = ats_encoder_update_quad(&s_enc,
                                             gpio_get_level((gpio_num_t)ATS_PIN_ENC_A) != 0,
                                             gpio_get_level((gpio_num_t)ATS_PIN_ENC_B) != 0);
        ats_btn_event_t bev = ats_encoder_update_btn(&s_enc,
                                                     gpio_get_level((gpio_num_t)ATS_PIN_ENC_SW) == 0,
                                                     now_ms);

        bool do_radio = false;
        bool do_bl = false;
        bool do_rot = false;
        bool do_draw = false;
        bool do_save_prefs = false;
        ats_ui_state_t ui_snap;
        ats_ui_telemetry_t tel_snap;

        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(10)) == pdTRUE) {
            now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            if (rot != 0) {
                (void)ats_ui_on_rotate(&s_ui, rot);
                s_ui_redraw_req = true;
            }
            if (bev != ATS_BTN_NONE) {
                (void)ats_ui_on_button(&s_ui, bev);
                s_ui_redraw_req = true;
            }
            uint32_t acts = ats_ui_take_actions(&s_ui);
            if ((acts & (uint32_t)ATS_ACT_WIFI_TOGGLE) != 0u) {
                s_ctrl_req.has_wifi_req = true;
                s_ctrl_req.wifi_on = s_ui.wifi_on;
            }
            if ((acts & (uint32_t)ATS_ACT_DNR_TOGGLE) != 0u) {
                s_ctrl_req.has_dnr_req = true;
                s_ctrl_req.dnr_on = s_ui.dnr_on;
            }
            if ((acts & (uint32_t)ATS_ACT_USB_AUDIO_TOGGLE) != 0u) {
                s_ctrl_req.has_usb_audio_req = true;
                s_ctrl_req.usb_audio_on = s_ui.usb_audio_on;
            }
            if ((acts & (uint32_t)(ATS_ACT_RADIO_APPLY | ATS_ACT_BACKLIGHT_APPLY |
                                   ATS_ACT_ROTATION_APPLY | ATS_ACT_MODE_CHANGED |
                                   ATS_ACT_SPEAKER_TOGGLE)) != 0u) {
                s_prefs_dirty = true;
                s_prefs_dirty_since_ms = now_ms;
            }
            do_radio = s_ui.dirty_radio;
            do_bl = s_ui.dirty_backlight;
            do_rot = s_ui.dirty_rotation;
            s_ui.dirty_radio = false;
            s_ui.dirty_backlight = false;
            s_ui.dirty_rotation = false;
            if (s_prefs_dirty && (uint32_t)(now_ms - s_prefs_dirty_since_ms) >= PREFS_DEBOUNCE_MS) {
                do_save_prefs = true;
                s_prefs_dirty = false;
            }
            if (s_ui_redraw_req || do_rot || (uint32_t)(now_ms - last_lcd_ms) >= 200u) {
                do_draw = true;
                s_ui_redraw_req = false;
            }
            s_tel.adc_rms_pct = (uint8_t)__atomic_load_n(&s_adc_rms_atomic, __ATOMIC_RELAXED);
            s_tel.si4732_ok = ats_si4732_is_ok();
            s_tel.patch_loaded = (s_patch_len > 0u);
            ui_snap = s_ui;
            tel_snap = s_tel;
            xSemaphoreGive(s_lock);
        } else {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }

        if (do_radio) {
            (void)ats_si4732_apply(&ui_snap, s_patch_buf, s_patch_len);
        }
        if (do_bl) {
            ats_lcd_set_backlight(ui_snap.backlight_pct);
        }
        if (do_rot) {
            ats_lcd_set_rotation(ui_snap.rotate_180);
        }
        if (do_save_prefs) {
            (void)prefs_save_to_nvs(&ui_snap);
        }
        if ((uint32_t)(now_ms - last_rsq_ms) >= 500u) {
            si4732_rsq_t rsq;
            last_rsq_ms = now_ms;
            if (ats_si4732_poll_rsq(&rsq) &&
                xSemaphoreTake(s_lock, pdMS_TO_TICKS(10)) == pdTRUE) {
                s_tel.rssi_dbuv = rsq.rssi_dbuv;
                s_tel.snr_db = rsq.snr_db;
                xSemaphoreGive(s_lock);
            }
        }
        if ((uint32_t)(now_ms - last_bat_ms) >= 2000u) {
            uint16_t mv = 0u;
            bool usb = false;
            last_bat_ms = now_ms;
            vbat_sample(&mv, &usb);
            if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(10)) == pdTRUE) {
                s_tel.vbat_mv = mv;
                s_tel.usb_power = usb;
                xSemaphoreGive(s_lock);
            }
        }
        if (do_draw) {
            last_lcd_ms = now_ms;
            ats_lcd_draw_frame(&ui_snap, &tel_snap);
        }
        if ((uint32_t)(now_ms - last_tel_ms) >= 1000u) {
            last_tel_ms = now_ms;
            ats_mini_emit_telemetry();
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

int ats_mini_board_start(void)
{
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        (void)nvs_flash_erase();
        (void)nvs_flash_init();
    }

    s_lock = xSemaphoreCreateMutex();
    if (!s_lock) {
        return -1;
    }

    ats_ui_init(&s_ui);
    memset(&s_tel, 0, sizeof(s_tel));
    patch_load_from_nvs();
    if (s_patch_len > 0u) {
        s_ui.mode = ATS_MODE_ECZAS_SSB;
        s_tel.patch_loaded = true;
    }
    (void)prefs_load_from_nvs();
    /* Opt-in Wi-Fi, DNR, USB Audio are ALWAYS strictly OFF at boot */
    s_ui.wifi_on = false;
    s_ui.dnr_on = false;
    s_ui.usb_audio_on = false;

    /* Power on rail + SI4732 first so LCD LDO is active before LCD init */
    (void)ats_si4732_init();
    (void)ats_lcd_init();
    ats_lcd_set_backlight(s_ui.backlight_pct);
    ats_lcd_set_rotation(s_ui.rotate_180);
    snprintf(s_tel.panel_name, sizeof(s_tel.panel_name), "%s", ats_lcd_panel_name());
    s_tel.si4732_ok = ats_si4732_is_ok();

    encoder_gpio_init();
    vbat_adc_init();
    vbat_sample(&s_tel.vbat_mv, &s_tel.usb_power);

    (void)ats_si4732_apply(&s_ui, s_patch_buf, s_patch_len);
    s_ui.dirty_radio = false;
    s_ui.dirty_backlight = false;
    s_ui.dirty_rotation = false;
    (void)ats_ui_take_actions(&s_ui);
    ats_lcd_draw_frame(&s_ui, &s_tel);

    if (xTaskCreatePinnedToCore(ats_ui_task, "ats_ui", 8192, NULL, 6, NULL, 0) != pdPASS) {
        ESP_LOGE(TAG, "ats_ui task create failed");
        return -1;
    }
    ESP_LOGI(TAG, "ATS-Mini V4 board ready (panel=%s, si4732=%d, patch=%u B)",
             s_tel.panel_name, s_tel.si4732_ok ? 1 : 0, (unsigned)s_patch_len);
    return 0;
}
