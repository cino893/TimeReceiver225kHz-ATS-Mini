#include "ats_mini_board.h"
#include "ats_mini_lcd.h"
#include "ats_mini_si4732.h"
#include "hal_esp32.h"
#include "usb_device.h"

#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_attr.h"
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
/* LCD "ZMIANA TRYBU USB" / "TRYB BOOTLOADER..." notice + reply flush before restart. */
#define USB_REBOOT_DELAY_MS 400u

static SemaphoreHandle_t s_lock;
static ats_ui_state_t s_ui;
static ats_ui_telemetry_t s_tel;
static ats_encoder_t s_enc;
static adc_oneshot_unit_handle_t s_adc1;

/* H6: IRAM-safe GPIO ANYEDGE quadrature decoder so fast knob turns / LCD redraws never drop steps */
static const int8_t DRAM_ATTR ENC_ISR_QUAD_LUT[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
};
static uint8_t DRAM_ATTR s_enc_isr_prev_ab = 3u;
static int8_t DRAM_ATTR s_enc_isr_accum = 0;
static int32_t DRAM_ATTR s_enc_isr_steps = 0;
static int32_t DRAM_ATTR s_enc_isr_half_step = 0;

/* Active SSB patch buffer (single-owner read/write inside ats_ui_task — M2 race-free!) */
static uint8_t s_patch_buf[SI4732_MAX_PATCH_BYTES];
static size_t s_patch_len;

/* M2: Dynamic staging buffer allocated ONLY during active PATCH BEGIN..END (0 B steady-state SRAM) */
static uint8_t *s_patch_rx_buf;
static bool s_patch_rx_active;
static size_t s_patch_rx_expected;
static size_t s_patch_rx_pos;
static uint32_t s_patch_rx_crc;

/* M2: Deferred NVS commit/clear handoff from app_task -> ats_ui_task (never blocks app_task or holds s_lock) */
static uint8_t *s_patch_commit_buf;
static size_t s_patch_commit_len;
static uint32_t s_patch_commit_crc;
static bool s_patch_clear_req;

static uint32_t s_adc_rms_atomic;
static uint32_t s_radio_mode_atomic = (uint32_t)ATS_MODE_JEDYNKA_AM;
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
    /* M1: Erase prior 15.9 KB blob first so overwriting an existing patch never fails with NO_FREE_PAGES */
    (void)nvs_erase_key(h, "blob");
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
}

static void IRAM_ATTR enc_gpio_isr(void *arg)
{
    (void)arg;
    uint8_t cur = (uint8_t)(((gpio_get_level((gpio_num_t)ATS_PIN_ENC_A) != 0) ? 2u : 0u) |
                            ((gpio_get_level((gpio_num_t)ATS_PIN_ENC_B) != 0) ? 1u : 0u));
    uint8_t idx = (uint8_t)((s_enc_isr_prev_ab << 2) | cur);
    s_enc_isr_prev_ab = cur;
    int8_t step = ENC_ISR_QUAD_LUT[idx];
    int8_t thresh = (__atomic_load_n(&s_enc_isr_half_step, __ATOMIC_RELAXED) != 0) ? 2 : 4;
    if (step == 0) {
        if (cur == 3u) {
            s_enc_isr_accum = 0;
        }
        return;
    }
    s_enc_isr_accum = (int8_t)(s_enc_isr_accum + step);
    if (s_enc_isr_accum >= thresh) {
        s_enc_isr_accum = 0;
        (void)__atomic_fetch_add(&s_enc_isr_steps, 1, __ATOMIC_RELAXED);
    } else if (s_enc_isr_accum <= -thresh) {
        s_enc_isr_accum = 0;
        (void)__atomic_fetch_add(&s_enc_isr_steps, -1, __ATOMIC_RELAXED);
    } else if (cur == 3u) {
        /* Rest-state resync on detent AB=11 */
        s_enc_isr_accum = 0;
    }
}

static void encoder_gpio_init(void)
{
    const gpio_num_t quad_pins[2] = {
        (gpio_num_t)ATS_PIN_ENC_A,
        (gpio_num_t)ATS_PIN_ENC_B,
    };
    for (int i = 0; i < 2; ++i) {
        gpio_config_t io;
        memset(&io, 0, sizeof(io));
        io.pin_bit_mask = 1ULL << (unsigned)quad_pins[i];
        io.mode = GPIO_MODE_INPUT;
        io.pull_up_en = GPIO_PULLUP_ENABLE;
        io.intr_type = GPIO_INTR_ANYEDGE;
        (void)gpio_config(&io);
    }
    gpio_config_t sw;
    memset(&sw, 0, sizeof(sw));
    sw.pin_bit_mask = 1ULL << (unsigned)ATS_PIN_ENC_SW;
    sw.mode = GPIO_MODE_INPUT;
    sw.pull_up_en = GPIO_PULLUP_ENABLE;
    sw.intr_type = GPIO_INTR_DISABLE;
    (void)gpio_config(&sw);

    bool a0 = gpio_get_level((gpio_num_t)ATS_PIN_ENC_A) != 0;
    bool b0 = gpio_get_level((gpio_num_t)ATS_PIN_ENC_B) != 0;
    ats_encoder_init(&s_enc, a0, b0, gpio_get_level((gpio_num_t)ATS_PIN_ENC_SW) == 0);
    s_enc_isr_prev_ab = (uint8_t)((a0 ? 2u : 0u) | (b0 ? 1u : 0u));
    s_enc_isr_accum = 0;
    __atomic_store_n(&s_enc_isr_steps, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&s_enc_isr_half_step, s_ui.enc_half_step ? 1 : 0, __ATOMIC_RELAXED);

    esp_err_t isr_err = gpio_install_isr_service(0);
    if (isr_err == ESP_OK || isr_err == ESP_ERR_INVALID_STATE) {
        (void)gpio_isr_handler_add((gpio_num_t)ATS_PIN_ENC_A, enc_gpio_isr, NULL);
        (void)gpio_isr_handler_add((gpio_num_t)ATS_PIN_ENC_B, enc_gpio_isr, NULL);
    } else {
        ESP_LOGW(TAG, "gpio_install_isr_service failed: %s", esp_err_to_name(isr_err));
    }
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

void ats_mini_set_sync_state(bool window_active, uint16_t rem_s, bool auto_on)
{
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (s_tel.wifi_sync_window != window_active || s_tel.wifi_sync_rem_s != rem_s ||
            s_tel.wifi_sync_auto != auto_on) {
            s_tel.wifi_sync_window = window_active;
            s_tel.wifi_sync_rem_s = rem_s;
            s_tel.wifi_sync_auto = auto_on;
            s_ui_redraw_req = true;
        }
        xSemaphoreGive(s_lock);
    }
}

bool ats_mini_poll_ctrl_req(ats_board_ctrl_req_t *out)
{
    if (!out || !s_lock) return false;
    memset(out, 0, sizeof(*out));
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    bool any = s_ctrl_req.has_wifi_req || s_ctrl_req.has_dnr_req;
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
    if (s_ui.usb_audio_on != usb_audio_on) {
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

void ats_mini_update_time(int64_t posix_us, bool has_fix, bool frame_sync, float cnr_db, float f_if_hz)
{
    if (!s_lock) return;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) != pdTRUE) return;
    s_tel.fix_ok = has_fix;
    s_tel.frame_sync = frame_sync;
    s_tel.cnr_db = cnr_db;
    s_tel.f_if_hz = f_if_hz;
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

static void patch_rx_abort_locked(void)
{
    s_patch_rx_active = false;
    s_patch_rx_expected = 0u;
    s_patch_rx_pos = 0u;
    s_patch_rx_crc = 0u;
    if (s_patch_rx_buf != NULL) {
        free(s_patch_rx_buf);
        s_patch_rx_buf = NULL;
    }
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
        patch_rx_abort_locked();
        if (s_patch_commit_buf != NULL) {
            free(s_patch_commit_buf);
            s_patch_commit_buf = NULL;
            s_patch_commit_len = 0u;
        }
        s_patch_clear_req = true;
        s_ui_redraw_req = true;
        (void)eczas_hal_diag_write_line("PATCH ok cleared\n");
        return;
    }
    if (ci_prefix(args, "BEGIN ")) {
        unsigned long len = 0ul;
        unsigned long crc = 0ul;
        patch_rx_abort_locked();
        if (sscanf(args + 6, "%lu %lx", &len, &crc) == 2 &&
            len >= SI4732_PATCH_CHUNK_BYTES && len <= SI4732_MAX_PATCH_BYTES &&
            (len % SI4732_PATCH_CHUNK_BYTES) == 0u) {
            /* M2: Allocate staging buffer ONLY during active upload (0 B steady-state SRAM) */
            s_patch_rx_buf = (uint8_t *)malloc((size_t)len);
            if (!s_patch_rx_buf) {
                (void)eczas_hal_diag_write_line("PATCH err oom\n");
                return;
            }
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
        if (!s_patch_rx_active || !s_patch_rx_buf) {
            (void)eczas_hal_diag_write_line("PATCH err not_started\n");
            return;
        }
        size_t rem = s_patch_rx_expected - s_patch_rx_pos;
        int n = si4732_hex_decode(args + 5, s_patch_rx_buf + s_patch_rx_pos, rem);
        if (n <= 0) {
            patch_rx_abort_locked();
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
        if (!s_patch_rx_active || !s_patch_rx_buf || s_patch_rx_pos != s_patch_rx_expected) {
            patch_rx_abort_locked();
            (void)eczas_hal_diag_write_line("PATCH err len_mismatch\n");
            return;
        }
        if (!si4732_patch_validate(s_patch_rx_buf, s_patch_rx_pos, s_patch_rx_crc, true)) {
            patch_rx_abort_locked();
            (void)eczas_hal_diag_write_line("PATCH err crc_or_format\n");
            return;
        }
        /* M2: Hand off validated buffer to ats_ui_task for non-blocking NVS save & atomic swap */
        if (s_patch_commit_buf != NULL) {
            free(s_patch_commit_buf);
        }
        s_patch_commit_buf = s_patch_rx_buf;
        s_patch_commit_len = s_patch_rx_pos;
        s_patch_commit_crc = s_patch_rx_crc;
        s_patch_rx_buf = NULL;
        s_patch_rx_active = false;
        s_patch_rx_expected = 0u;
        s_patch_rx_pos = 0u;
        s_patch_clear_req = false;
        s_ui_redraw_req = true;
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
        s_ui.speaker_on = false;
    }
    s_ui.wifi_on = keep_wifi;
    s_ui.dnr_on = keep_dnr;
    s_ui.usb_audio_on = keep_usb;
    s_ui.usb_mode = (uint8_t)usb_dev_mode();
    s_ui.usb_mode_sel = s_ui.usb_mode;
    __atomic_store_n(&s_enc_isr_half_step, s_ui.enc_half_step ? 1 : 0, __ATOMIC_RELAXED);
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
        if (ci_prefix(m, "SSB") || ci_prefix(m, "ECZAS")) {
            s_ui.mode = ATS_MODE_ECZAS_SSB;
            s_ui.speaker_on = false;
        } else if (ci_prefix(m, "AM")) {
            s_ui.mode = ATS_MODE_JEDYNKA_AM;
        } else if (ci_prefix(m, "LW")) {
            s_ui.mode = ATS_MODE_LW_TUNE;
        }
        s_ui.dirty_radio = true;
        s_ui_redraw_req = true;
        prefs_mark_dirty_locked();
        handled = 1;
    } else if (ci_prefix(raw_line, "RADIO ECZAS")) {
        s_ui.mode = ATS_MODE_ECZAS_SSB;
        s_ui.speaker_on = false;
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
        int32_t isr_steps = __atomic_exchange_n(&s_enc_isr_steps, 0, __ATOMIC_ACQ_REL);
        if (isr_steps > 16) isr_steps = 16;
        if (isr_steps < -16) isr_steps = -16;
        ats_btn_event_t bev = ats_encoder_update_btn(&s_enc,
                                                     gpio_get_level((gpio_num_t)ATS_PIN_ENC_SW) == 0,
                                                     now_ms);

        bool do_radio = false;
        bool do_bl = false;
        bool do_rot = false;
        bool do_draw = false;
        bool do_save_prefs = false;
        bool do_patch_clear = false;
        bool do_bootloader = false;
        int do_usb_mode = -1;
        uint8_t *commit_buf = NULL;
        size_t commit_len = 0u;
        uint32_t commit_crc = 0u;
        ats_ui_state_t ui_snap;
        ats_ui_telemetry_t tel_snap;

        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(10)) == pdTRUE) {
            now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            if (isr_steps != 0) {
                int8_t dir = (isr_steps > 0) ? 1 : -1;
                int32_t cnt = (isr_steps > 0) ? isr_steps : -isr_steps;
                for (int32_t k = 0; k < cnt; ++k) {
                    (void)ats_ui_on_rotate(&s_ui, dir);
                }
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
            if ((acts & (uint32_t)ATS_ACT_USB_MODE_APPLY) != 0u) {
                do_usb_mode = (int)s_ui.usb_mode;
            }
            if ((acts & (uint32_t)ATS_ACT_BOOTLOADER) != 0u) {
                do_bootloader = true;
            }
            /* Reboot pending (LCD, CLI, 1200 baud, patch auto-switch): show the notice */
            {
                usb_dev_reboot_t rb = usb_dev_pending_reboot();
                uint8_t want = (rb == USB_DEV_REBOOT_BOOTLOADER) ? (uint8_t)ATS_USB_REBOOT_BOOTLOADER :
                               (rb == USB_DEV_REBOOT_MODE)       ? (uint8_t)ATS_USB_REBOOT_MODE :
                                                                   (uint8_t)ATS_USB_REBOOT_NONE;
                if (s_tel.usb_reboot != want) {
                    s_tel.usb_reboot = want;
                    if (rb == USB_DEV_REBOOT_MODE) {
                        s_ui.usb_mode = (uint8_t)usb_dev_pending_mode();
                    }
                    s_ui_redraw_req = true;
                }
            }
            if ((acts & (uint32_t)ATS_ACT_ENCODER_APPLY) != 0u) {
                __atomic_store_n(&s_enc_isr_half_step, s_ui.enc_half_step ? 1 : 0, __ATOMIC_RELAXED);
            }
            if ((acts & (uint32_t)(ATS_ACT_RADIO_APPLY | ATS_ACT_BACKLIGHT_APPLY |
                                   ATS_ACT_ROTATION_APPLY | ATS_ACT_MODE_CHANGED |
                                   ATS_ACT_SPEAKER_TOGGLE | ATS_ACT_ENCODER_APPLY)) != 0u) {
                s_prefs_dirty = true;
                s_prefs_dirty_since_ms = now_ms;
            }
            /* M2: Pick up deferred NVS patch commit / clear work to execute outside s_lock */
            if (s_patch_clear_req) {
                do_patch_clear = true;
                s_patch_clear_req = false;
            } else if (s_patch_commit_buf != NULL) {
                commit_buf = s_patch_commit_buf;
                commit_len = s_patch_commit_len;
                commit_crc = s_patch_commit_crc;
                s_patch_commit_buf = NULL;
                s_patch_commit_len = 0u;
                s_patch_commit_crc = 0u;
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
            s_tel.ssb_active = ats_si4732_is_ssb_active();
            s_tel.patch_loaded = (s_patch_len > 0u);
            ui_snap = s_ui;
            tel_snap = s_tel;
            xSemaphoreGive(s_lock);
        } else {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        __atomic_store_n(&s_radio_mode_atomic, (uint32_t)ui_snap.mode, __ATOMIC_RELAXED);

        if (do_usb_mode >= 0 || do_bootloader) {
            char msg[112];
            /* Keep radio/display prefs that are still inside the 3 s debounce. */
            (void)prefs_save_to_nvs(&ui_snap);
            s_prefs_dirty = false;
            if (do_bootloader) {
                (void)eczas_hal_diag_write_line(
                    "USB BOOTLOADER (LCD menu; ROM USB download mode, USB JTAG/serial 303A:1001)\n");
                usb_dev_request_bootloader(USB_REBOOT_DELAY_MS);
            } else if (usb_dev_request_mode((eczas_usb_mode_t)do_usb_mode, USB_REBOOT_DELAY_MS) == 0) {
                snprintf(msg, sizeof(msg), "USB MODE %s (LCD menu; rebooting)\n",
                         usb_mode_info((eczas_usb_mode_t)do_usb_mode)->cmd_name);
                (void)eczas_hal_diag_write_line(msg);
            } else {
                (void)eczas_hal_diag_write_line("ERR USB MODE nvs_write\n");
            }
        }

        if (do_patch_clear) {
            patch_clear_nvs();
            s_patch_len = 0u;
            if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
                s_tel.patch_loaded = false;
                if (s_ui.mode == ATS_MODE_ECZAS_SSB) {
                    s_ui.mode = ATS_MODE_JEDYNKA_AM;
                }
                s_ui.dirty_radio = true;
                s_ui_redraw_req = true;
                prefs_mark_dirty_locked();
                ui_snap = s_ui;
                tel_snap = s_tel;
                xSemaphoreGive(s_lock);
            }
            do_radio = true;
        } else if (commit_buf != NULL) {
            bool saved = patch_save_to_nvs(commit_buf, commit_len, commit_crc);
            if (saved && commit_len <= sizeof(s_patch_buf)) {
                memcpy(s_patch_buf, commit_buf, commit_len);
                s_patch_len = commit_len;
                if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
                    s_tel.patch_loaded = true;
                    s_ui.mode = ATS_MODE_ECZAS_SSB;
                    s_ui.speaker_on = false;
                    s_ui.dirty_radio = true;
                    s_ui_redraw_req = true;
                    prefs_mark_dirty_locked();
                    ui_snap = s_ui;
                    tel_snap = s_tel;
                    xSemaphoreGive(s_lock);
                }
                do_radio = true;
                (void)eczas_hal_diag_write_line("PATCH ok saved_and_active\n");
                /* Web Serial is no longer needed after a verified patch: Monitor
                 * switches itself to Plug & Play Czas (NMEA); any other mode the
                 * user picked stays. Prefs (e-CzasPL 225) are saved before reboot. */
                eczas_usb_mode_t next = usb_mode_after_patch(usb_dev_mode(), true);
                if (next != usb_dev_mode()) {
                    (void)prefs_save_to_nvs(&ui_snap);
                    s_prefs_dirty = false;
                    if (usb_dev_request_mode(next, USB_REBOOT_DELAY_MS) == 0) {
                        (void)eczas_hal_diag_write_line("USB MODE TIME (auto after patch; rebooting)\n");
                    } else {
                        (void)eczas_hal_diag_write_line("ERR USB MODE nvs_write\n");
                    }
                }
            } else {
                (void)eczas_hal_diag_write_line("PATCH err nvs_write\n");
            }
            free(commit_buf);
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

bool ats_mini_boot_button_held(void)
{
    gpio_config_t io;
    int low = 0;

    memset(&io, 0, sizeof(io));
    io.pin_bit_mask = 1ULL << ATS_PIN_ENC_SW;
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    if (gpio_config(&io) != ESP_OK) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(5));
    for (int i = 0; i < 5; ++i) {
        low += (gpio_get_level((gpio_num_t)ATS_PIN_ENC_SW) == 0) ? 1 : 0;
        vTaskDelay(pdMS_TO_TICKS(4));
    }
    return low == 5;
}

ats_radio_mode_t ats_mini_get_radio_mode(void)
{
    return (ats_radio_mode_t)__atomic_load_n(&s_radio_mode_atomic, __ATOMIC_RELAXED);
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
        s_ui.speaker_on = false;
        s_tel.patch_loaded = true;
    }
    (void)prefs_load_from_nvs();
    /* Opt-in Wi-Fi, DNR, USB Audio are ALWAYS strictly OFF at boot */
    s_ui.wifi_on = false;
    s_ui.dnr_on = false;
    s_ui.usb_audio_on = false;
    s_ui.usb_mode = (uint8_t)usb_dev_mode();
    s_ui.usb_mode_sel = s_ui.usb_mode;
    __atomic_store_n(&s_radio_mode_atomic, (uint32_t)s_ui.mode, __ATOMIC_RELAXED);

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
    s_tel.si4732_ok = ats_si4732_is_ok();
    s_tel.ssb_active = ats_si4732_is_ssb_active();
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
