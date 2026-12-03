#include "am_radio_dsp.h"
#include "hal_esp32.h"
#include "net_proto.h"
#include "usb_device.h"
#include "usb_mode_proto.h"
#include "wifi_server.h"
#ifdef BOARD_ATS_MINI_V4
#include "ats_mini_board.h"
#endif

#include "eczas/config.h"
#include "eczas/demod.h"
#include "eczas_app/app.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <math.h>
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Demodulator state is about 40 KB (phase rings and the NCO table).
 * It stays in BSS. The dsp task stack has to cover filtered_frame's
 * sim[2400] plus refine_t0's ref[1920], about 20 KB, so the stack is 40 KB.
 * Demod callbacks only copy an event into the queue below. Frame decode
 * and the timekeeper run on app_task, which is the only caller of
 * eczas_app_*. */

static eczas_demod_t g_demod;
static eczas_demod_config_t g_demod_cfg;
static eczas_app_t g_app;
static am_radio_dsp_t g_am_dsp;
static uint8_t g_ulaw_pkt[AM_RADIO_PACKET_SAMPLES];
static size_t g_ulaw_len;
static int64_t passed;

#if defined(CONFIG_ECZAS_DEFAULT_RX_MODE_WIDEBAND_RADIO) && CONFIG_ECZAS_DEFAULT_RX_MODE_WIDEBAND_RADIO
#define ECZAS_BOOT_RX_MODE ECZAS_RX_MODE_WIDEBAND_RADIO
#else
#define ECZAS_BOOT_RX_MODE ECZAS_RX_MODE_NARROWBAND
#endif

#if defined(CONFIG_ECZAS_AUDIO_PIN_DEFAULT) && CONFIG_ECZAS_AUDIO_PIN_DEFAULT
#define ECZAS_BOOT_AUDIO_PIN 1
#else
#define ECZAS_BOOT_AUDIO_PIN 0
#endif

/* Reply flush + LCD notice before a USB mode reboot re-enumerates the device. */
#define ECZAS_USB_REBOOT_DELAY_MS 300u

static int g_cfg_mode = ECZAS_BOOT_RX_MODE;
static int g_cfg_audio_pin = ECZAS_BOOT_AUDIO_PIN;
static int g_cfg_audio_usb = 0; /* Opt-in only: ALWAYS OFF at boot */
static int g_cfg_dnr = 0;       /* Opt-in only: ALWAYS OFF at boot */
static int g_dcd_on;
static int64_t g_last_wifi_sync_us;
#ifdef BOARD_ATS_MINI_V4
/* app_task only: user's [✓] Serwer HTTP + Wi-Fi choice (stays 1 during the xx:57 listen window). */
static int g_wifi_user_on;
static ats_sync_sched_t g_sync;
static int64_t g_sync_poll_us;
#define ATS_SYNC_EDGE_SLACK_US 400000LL
#endif

static const char *TAG = "eczas";

/* Do not run a frame decode when the next 1PPS, LED or FIX edge is closer
 * than this. emit_pulse arms that edge, and '$' has to leave within 2 ms. */
#define APP_EVT_SLACK_US 50000LL

/* A few events per second: DCD edges, one frame, stats at 1 Hz. app_task
 * drains on every iteration that still has 50 ms of slack, so 16 entries
 * is seconds of backlog. A normal run does not drop. */
#define DEMOD_EVT_DEPTH 16
#define DEMOD_EVT_DRAIN_MAX 32

/* Longest single block in app_task. Bounds the diag flush latency. */
#define APP_IDLE_WAIT_MS 20

/* app_task converts microseconds to ticks as 1 tick = 1 ms, and waits
 * 2 ticks for the PPS notify inside the 2 ms NMEA window. */
#if defined(CONFIG_FREERTOS_HZ) && CONFIG_FREERTOS_HZ != 1000
#error "app_task timing needs CONFIG_FREERTOS_HZ=1000 (sdkconfig.defaults)"
#endif

enum {
    DEMOD_EVT_DCD = 1,
    DEMOD_EVT_FRAME = 2,
    DEMOD_EVT_STATS = 3
};

typedef struct demod_evt {
    int kind;
    int dcd_on;
    uint32_t epoch;
    int64_t sample_q16;
    union {
        eczas_demod_frame_t frame;
        eczas_demod_stats_t stats;
    } u;
} demod_evt_t;

static StaticQueue_t g_evq_buf;
static uint8_t g_evq_storage[DEMOD_EVT_DEPTH * sizeof(demod_evt_t)];
static QueueHandle_t g_evq;

static TaskHandle_t g_app_task;
static uint32_t g_evq_drops;
static uint32_t g_evq_drops_logged;
static uint32_t g_off_task_logged;

static void note_off_app_task(void)
{
    if (__atomic_exchange_n(&g_off_task_logged, 1u, __ATOMIC_RELAXED) != 0u)
        return;
    (void)eczas_hal_log_evt("app call off app_task");
}

static void report_evq_drops(void)
{
    uint32_t n = __atomic_load_n(&g_evq_drops, __ATOMIC_RELAXED);
    char text[48];

    if (n == g_evq_drops_logged)
        return;
    snprintf(text, sizeof text, "evq drops %lu", (unsigned long)n);
    if (eczas_hal_log_evt(text) == 0)
        g_evq_drops_logged = n;
}

/* dsp_task. Copy the event and return. Timeout 0: never block. The event is
 * stamped with the sample timebase epoch it was produced in. */
static void enq_or_drop(demod_evt_t *ev)
{
    ev->epoch = eczas_hal_timebase_epoch();
    if (!g_evq || xQueueSend(g_evq, ev, 0) != pdTRUE)
        __atomic_fetch_add(&g_evq_drops, 1u, __ATOMIC_RELAXED);
}

static void enq_dcd(void *user, int on, int64_t sample_q16)
{
    demod_evt_t ev;

    (void)user;
    memset(&ev, 0, sizeof ev);
    ev.kind = DEMOD_EVT_DCD;
    ev.dcd_on = on;
    ev.sample_q16 = sample_q16;
    enq_or_drop(&ev);
}

static void enq_frame(void *user, const eczas_demod_frame_t *frame)
{
    demod_evt_t ev;

    (void)user;
    if (!frame)
        return;
    memset(&ev, 0, sizeof ev);
    ev.kind = DEMOD_EVT_FRAME;
    ev.u.frame = *frame;
    enq_or_drop(&ev);
}

static void enq_stats(void *user, const eczas_demod_stats_t *stats)
{
    demod_evt_t ev;

    (void)user;
    if (!stats)
        return;
    memset(&ev, 0, sizeof ev);
    ev.kind = DEMOD_EVT_STATS;
    ev.u.stats = *stats;
    enq_or_drop(&ev);
}

/* 1 when the next scheduled edge is at least slack_us ahead, or when
 * nothing is scheduled. An edge that is already due is not slack. */
static int app_slack_ge_us(int64_t slack_us)
{
    int64_t now = eczas_hal_read_us();
    int64_t next = eczas_app_next_event_us(&g_app);

    if (next == INT64_MAX)
        return 1;
    if (next <= now)
        return 0;
    return (next - now) >= slack_us;
}

static int app_slack_ge_50ms(void)
{
    return app_slack_ge_us(APP_EVT_SLACK_US);
}

/* Only call from app_task. Applies queued demod events while the next
 * edge is at least 50 ms away. The task check is the guard on the three
 * eczas_app_on_* calls: any other task emits one EVT and does not touch
 * the app. */
static void drain_demod_events(void)
{
    int taken = 0;

    while (taken < DEMOD_EVT_DRAIN_MAX) {
        demod_evt_t ev;
        TaskHandle_t self = xTaskGetCurrentTaskHandle();
        TaskHandle_t app = __atomic_load_n(&g_app_task, __ATOMIC_ACQUIRE);

        if (self != app) {
            note_off_app_task();
            return;
        }
        if (!app_slack_ge_50ms())
            return;
        if (!g_evq || xQueueReceive(g_evq, &ev, 0) != pdTRUE)
            return;
        taken++;
        /* Sample indices from before an ADC resume cannot be mapped to
         * local time any more (ATS-Mini Wi-Fi pause); drop them. */
        if (ev.epoch != eczas_hal_timebase_epoch())
            continue;
        if (ev.kind == DEMOD_EVT_DCD) {
            g_dcd_on = ev.dcd_on ? 1 : 0;
            eczas_app_on_dcd(&g_app, ev.dcd_on, ev.sample_q16);
        } else if (ev.kind == DEMOD_EVT_FRAME) {
            eczas_app_on_frame(&g_app, &ev.u.frame);
        } else if (ev.kind == DEMOD_EVT_STATS) {
            eczas_app_on_stats(&g_app, &ev.u.stats);
        }
    }
}

/* app_task. Block for up to ms until the demod queue is non-empty. The
 * event stays on the queue: drain_demod_events applies it with the 50 ms
 * check, so this only replaces a blind sleep with a wake-on-event. */
static void wait_demod_event(int ms)
{
    demod_evt_t peek;

    if (ms < 1)
        ms = 1;
    if (!g_evq) {
        vTaskDelay(pdMS_TO_TICKS((TickType_t)ms));
        return;
    }
    (void)xQueuePeek(g_evq, &peek, pdMS_TO_TICKS((TickType_t)ms));
}

static void emit_cfg_line(void)
{
    int mode = __atomic_load_n(&g_cfg_mode, __ATOMIC_ACQUIRE);
    int pin = __atomic_load_n(&g_cfg_audio_pin, __ATOMIC_ACQUIRE);
    int usb = __atomic_load_n(&g_cfg_audio_usb, __ATOMIC_ACQUIRE);
    int dnr = __atomic_load_n(&g_cfg_dnr, __ATOMIC_ACQUIRE);
    uint32_t lo_hz = eczas_hal_get_lo_hz();
    char line[128];

    snprintf(line, sizeof line,
             "CFG mode=%s audio_pin=%d audio_usb=%d dnr=%d lo_hz=%lu usb_mode=%s\n",
             mode == ECZAS_RX_MODE_WIDEBAND_RADIO ? "radio" : "time",
             pin ? 1 : 0, usb ? 1 : 0, dnr ? 1 : 0, (unsigned long)lo_hz,
             usb_mode_token(usb_dev_mode()));
    (void)eczas_hal_diag_write_line(line);
}

static void sync_wifi_time_snapshot(int force)
{
    int64_t now_local = eczas_hal_read_us();
    wifi_time_update_t upd;

    if (!force && (now_local - g_last_wifi_sync_us) < 500000LL)
        return;
    g_last_wifi_sync_us = now_local;

    memset(&upd, 0, sizeof upd);
    upd.local_us_at_update = now_local;
    upd.posix_us = eczas_app_posix_us(&g_app, now_local);
    upd.ref_unix_sec = g_app.have_last ? (g_app.last_posix_us / 1000000LL) : 0;
    upd.has_fix = eczas_app_fix(&g_app) ? 1 : 0;
    upd.leap_ind = g_app.leap_insert ? 1u : (g_app.leap_delete ? 2u : 0u);
    upd.dcd = g_dcd_on;
    upd.frm_recent = g_app.led1_lit ? 1 : 0;
    upd.cnr_db = g_app.cnr_db;
    upd.phase_rms_deg = g_app.phase_rms;
    upd.f_if_hz = g_app.f_if_hz;
    upd.rx_mode_radio = (__atomic_load_n(&g_cfg_mode, __ATOMIC_ACQUIRE) ==
                         ECZAS_RX_MODE_WIDEBAND_RADIO) ? 1 : 0;
    upd.audio_pin = __atomic_load_n(&g_cfg_audio_pin, __ATOMIC_ACQUIRE) ? 1 : 0;
    upd.audio_usb = __atomic_load_n(&g_cfg_audio_usb, __ATOMIC_ACQUIRE) ? 1 : 0;
    upd.dnr = __atomic_load_n(&g_cfg_dnr, __ATOMIC_ACQUIRE) ? 1 : 0;
    upd.usb_mode = (int)usb_dev_mode();
    wifi_server_update_time(&upd);
#ifdef BOARD_ATS_MINI_V4
    {
        wifi_ui_info_t wui;
        wifi_server_get_ui_info(&wui);
        ats_mini_update_time(upd.posix_us, upd.has_fix != 0,
                             upd.frm_recent != 0, upd.cnr_db, upd.f_if_hz);
        ats_mini_sync_system_state((ats_wifi_state_t)wui.state,
                                   wui.ip,
                                   wui.ssid,
                                   wui.ntp_active != 0,
                                   wui.ntp_requests,
                                   (g_wifi_user_on != 0) || (wifi_server_is_on() != 0),
                                   upd.dnr != 0,
                                   upd.audio_usb != 0);
    }
#endif
}

#ifdef BOARD_ATS_MINI_V4
/* C3 + M6: Single-owner ADC2 pause via dsp_task + full recovery if Wi-Fi fails to start.
 * Shared by user toggles and the xx:57 time-listen window. Returns 0 when the requested
 * radio owner (Wi-Fi or ADC2) is active. */
static int ats_wifi_hw(int enable, const char *ssid, const char *pass)
{
    int rc = 0;

    if (enable) {
        (void)eczas_hal_request_adc_pause(1, 200);
        ats_mini_set_wifi_paused(true);
        rc = (ssid != NULL) ? wifi_server_set_credentials(ssid, pass)
                            : wifi_server_start();
        if (rc != 0) {
            wifi_server_stop();
            if (eczas_hal_request_adc_pause(0, 200) == 0)
                ats_mini_set_wifi_paused(false);
        }
    } else {
        wifi_server_stop();
        if (eczas_hal_request_adc_pause(0, 200) == 0)
            ats_mini_set_wifi_paused(false);
    }
    return rc;
}

static void ats_sync_publish(void)
{
    ats_mini_set_sync_state(g_sync.active, g_sync.active ? g_sync.rem_s : 0u,
                            g_wifi_user_on != 0);
}

/* User-level Wi-Fi switch (encoder checkbox, WIFI ON/OFF/SET). An explicit
 * request always ends a running listen window. */
static void ats_wifi_apply(int enable, const char *ssid, const char *pass)
{
    ats_sync_sched_abort(&g_sync, (uint32_t)(eczas_hal_read_us() / 1000000LL));
    g_wifi_user_on = (ats_wifi_hw(enable, ssid, pass) == 0 && enable) ? 1 : 0;
    ats_sync_publish();
    sync_wifi_time_snapshot(1);
    wifi_server_emit_status();
}

/* app_task, ~4 Hz: run the pure-C xx:57 scheduler on the PCSK-225 clock. */
static void ats_sync_poll(void)
{
    int64_t now_local = eczas_hal_read_us();
    int64_t posix_us;
    int64_t posix_s;
    ats_sync_input_t in;
    ats_sync_event_t ev;
    char line[96];

    if (now_local - g_sync_poll_us < 250000LL)
        return;
    /* Starting/stopping Wi-Fi blocks app_task for a while: only do it with
     * >= 400 ms until the next 1PPS / LED / NMEA edge (retried next loop). */
    if (!app_slack_ge_us(ATS_SYNC_EDGE_SLACK_US))
        return;
    g_sync_poll_us = now_local;

    memset(&in, 0, sizeof in);
    posix_us = eczas_app_posix_us(&g_app, now_local);
    posix_s = posix_us / 1000000LL;
    in.wifi_user_on = g_wifi_user_on != 0;
    in.has_time = posix_us > 1700000000000000LL;
    /* CET/CEST are whole-hour offsets: UTC minute/second == local minute/second. */
    in.minute = in.has_time ? (uint8_t)((posix_s % 3600LL) / 60LL) : 0u;
    in.second = in.has_time ? (uint8_t)(posix_s % 60LL) : 0u;
    in.mono_s = (uint32_t)(now_local / 1000000LL);
    in.fix_seq = g_app.have_last ? (uint32_t)(g_app.last_posix_us / 1000000LL) : 0u;
    in.fix_age_s = ATS_SYNC_FIX_AGE_NONE;
    if (g_app.have_last && in.has_time && posix_s >= g_app.last_posix_us / 1000000LL) {
        int64_t age = posix_s - g_app.last_posix_us / 1000000LL;
        in.fix_age_s = age > 0xFFFFFFF0LL ? 0xFFFFFFF0u : (uint32_t)age;
    }

    ev = ats_sync_sched_step(&g_sync, &in);
    switch (ev) {
    case ATS_SYNC_EV_ENTER:
        snprintf(line, sizeof line,
                 "INF SYNC window start: Wi-Fi paused, ADC2 (IO11) listening %us\n",
                 (unsigned)g_sync.rem_s);
        (void)eczas_hal_diag_write_line(line);
        (void)ats_wifi_hw(0, NULL, NULL);
        break;
    case ATS_SYNC_EV_EXIT_FIX:
    case ATS_SYNC_EV_EXIT_TIMEOUT:
        snprintf(line, sizeof line, "INF SYNC window end (%s): Wi-Fi + HTTP/NTP resume\n",
                 ev == ATS_SYNC_EV_EXIT_FIX ? "fix" : "timeout");
        (void)eczas_hal_diag_write_line(line);
        if (ats_wifi_hw(1, NULL, NULL) != 0) {
            g_wifi_user_on = 0;
            (void)eczas_hal_diag_write_line("ERR SYNC Wi-Fi restart failed: Wi-Fi OFF\n");
        }
        break;
    case ATS_SYNC_EV_CANCEL:
    case ATS_SYNC_EV_NONE:
    default:
        break;
    }
    ats_sync_publish();
    if (ev != ATS_SYNC_EV_NONE) {
        sync_wifi_time_snapshot(1);
        wifi_server_emit_status();
        ats_mini_emit_telemetry();
    }
}

static void poll_ats_board_requests(void)
{
    ats_board_ctrl_req_t req;

    if (!ats_mini_poll_ctrl_req(&req))
        return;

    if (req.has_wifi_req) {
        ats_wifi_apply(req.wifi_on ? 1 : 0, NULL, NULL);
    }
    if (req.has_dnr_req) {
        __atomic_store_n(&g_cfg_dnr, req.dnr_on ? 1 : 0, __ATOMIC_RELEASE);
        emit_cfg_line();
    }
    ats_mini_emit_telemetry();
}
#endif

/* USB MODE / USB STATUS / BOOTLOADER. Replies are explicit command answers, so
 * they also reach the NMEA port (as non-'$' lines) without polluting it. */
static int handle_usb_cmd(const char *raw)
{
    eczas_usb_mode_t m = USB_MODE_DEFAULT;
    char line[200];
    size_t n;

    switch (usb_mode_parse_cmd(raw, &m)) {
    case USB_CMD_STATUS:
        n = usb_mode_format_status(line, sizeof line - 1u, usb_dev_mode());
        line[n] = '\n';
        line[n + 1u] = '\0';
        (void)eczas_hal_diag_write_line(line);
        return 1;
    case USB_CMD_BAD_MODE:
        (void)eczas_hal_diag_write_line("ERR USB MODE expects MONITOR|TIME|RADIO|RADIO_TIME\n");
        return 1;
    case USB_CMD_BOOTLOADER:
        (void)eczas_hal_diag_write_line(
            "USB BOOTLOADER (rebooting into ROM USB download mode, USB JTAG/serial 303A:1001)\n");
        usb_dev_request_bootloader(ECZAS_USB_REBOOT_DELAY_MS);
        return 1;
    case USB_CMD_SET_MODE:
        if (m == usb_dev_mode()) {
            snprintf(line, sizeof line, "USB MODE %s (already active)\n", usb_mode_info(m)->cmd_name);
        } else if (usb_dev_request_mode(m, ECZAS_USB_REBOOT_DELAY_MS) == 0) {
            snprintf(line, sizeof line, "USB MODE %s (rebooting; new USB PID 0x%04X %s)\n",
                     usb_mode_info(m)->cmd_name, (unsigned)usb_mode_pid(m), usb_mode_info(m)->profile);
        } else {
            snprintf(line, sizeof line, "ERR USB MODE %s nvs_write\n", usb_mode_info(m)->cmd_name);
        }
        (void)eczas_hal_diag_write_line(line);
        return 1;
    case USB_CMD_NONE:
    default:
        return 0;
    }
}

static void dispatch_cmd(const char *raw)
{
    net_wifi_cmd_t wcmd;
    am_radio_cmd_kind_t cmd;

    if (handle_usb_cmd(raw))
        return;
#ifdef BOARD_ATS_MINI_V4
    if (ats_mini_handle_cmd(raw))
        return;
#endif
    if (net_proto_parse_wifi_cmd(raw, &wcmd) != NET_WIFI_CMD_NONE) {
        switch (wcmd.kind) {
        case NET_WIFI_CMD_ON:
#ifdef BOARD_ATS_MINI_V4
            ats_wifi_apply(1, NULL, NULL);
            return;
#else
            (void)wifi_server_start();
            sync_wifi_time_snapshot(1);
            break;
#endif
        case NET_WIFI_CMD_OFF:
#ifdef BOARD_ATS_MINI_V4
            ats_wifi_apply(0, NULL, NULL);
            return;
#else
            wifi_server_stop();
            break;
#endif
        case NET_WIFI_CMD_SET:
#ifdef BOARD_ATS_MINI_V4
            ats_wifi_apply(1, wcmd.ssid, wcmd.pass);
            return;
#else
            (void)wifi_server_set_credentials(wcmd.ssid, wcmd.pass);
            sync_wifi_time_snapshot(1);
            break;
#endif
        case NET_WIFI_CMD_STATUS:
            break;
        default:
            break;
        }
        wifi_server_emit_status();
        return;
    }
    cmd = am_radio_parse_cmd(raw);
    if (cmd == AM_CMD_NONE)
        return;
    switch (cmd) {
    case AM_CMD_MODE_TIME:
        __atomic_store_n(&g_cfg_mode, ECZAS_RX_MODE_NARROWBAND, __ATOMIC_RELEASE);
        (void)eczas_hal_set_rx_mode(ECZAS_RX_MODE_NARROWBAND);
        break;
    case AM_CMD_MODE_RADIO:
#ifdef BOARD_ATS_MINI_V4
        /* H1: ATS-Mini uses SI4732 hardware AM/SSB modes; keep demod in narrowband mode */
        (void)eczas_hal_diag_write_line(
            "INF ATS-Mini uses SI4732 AM/SSB modes; MODE RADIO ignored\n");
#else
        __atomic_store_n(&g_cfg_mode, ECZAS_RX_MODE_WIDEBAND_RADIO, __ATOMIC_RELEASE);
        (void)eczas_hal_set_rx_mode(ECZAS_RX_MODE_WIDEBAND_RADIO);
#endif
        break;
    case AM_CMD_AUDIO_PIN_ON:
        __atomic_store_n(&g_cfg_audio_pin, 1, __ATOMIC_RELEASE);
        break;
    case AM_CMD_AUDIO_PIN_OFF:
        __atomic_store_n(&g_cfg_audio_pin, 0, __ATOMIC_RELEASE);
        break;
    case AM_CMD_AUDIO_USB_ON:
        __atomic_store_n(&g_cfg_audio_usb, 1, __ATOMIC_RELEASE);
        break;
    case AM_CMD_AUDIO_USB_OFF:
        __atomic_store_n(&g_cfg_audio_usb, 0, __ATOMIC_RELEASE);
        break;
    case AM_CMD_DNR_ON:
        __atomic_store_n(&g_cfg_dnr, 1, __ATOMIC_RELEASE);
        break;
    case AM_CMD_DNR_OFF:
        __atomic_store_n(&g_cfg_dnr, 0, __ATOMIC_RELEASE);
        break;
    case AM_CMD_STATUS:
        wifi_server_emit_status();
        break;
    default:
        break;
    }
    emit_cfg_line();
}

static void poll_usb_commands(void)
{
    char raw[300];
    int n;

    for (n = 0; n < 4; n++) {
        if (!eczas_hal_usb_read_cmd(raw, sizeof raw))
            break;
        eczas_hal_diag_reply_begin();
        dispatch_cmd(raw);
        eczas_hal_diag_reply_end();
    }
}

#ifndef BOARD_ATS_MINI_V4
/* XIAO has no LCD: holding BOOT (GPIO0) for 3 s while running returns any USB
 * mode to Monitor (holding it at power-on enters the ROM bootloader). */
static void poll_xiao_boot_button(void)
{
    static int64_t down_since;
    int64_t now = eczas_hal_read_us();

    if (gpio_get_level(GPIO_NUM_0) != 0) {
        down_since = 0;
        return;
    }
    if (down_since == 0) {
        down_since = now;
        return;
    }
    if (now - down_since < 3000000LL || usb_dev_pending_reboot() != USB_DEV_REBOOT_NONE)
        return;
    if (usb_dev_mode() != USB_MODE_MONITOR)
        (void)usb_dev_request_mode(USB_MODE_MONITOR, 100u);
    down_since = now;
}
#endif

static void flush_usb_audio_packet(void)
{
    char line[AM_RADIO_BASE64_MAX + 8u];
    size_t b64_n;

    if (g_ulaw_len == 0u)
        return;
    line[0] = 'A';
    line[1] = 'U';
    line[2] = 'D';
    line[3] = ' ';
    b64_n = am_base64_encode(g_ulaw_pkt, g_ulaw_len,
                             line + 4, sizeof line - 6u);
    g_ulaw_len = 0u;
    if (b64_n == 0u)
        return;
    line[4u + b64_n] = '\n';
    line[5u + b64_n] = '\0';
    (void)eczas_hal_diag_write_line(line);
}

static void drain_adc(void)
{
    int16_t buf[ECZAS_ADC_FRAME];
    int n = 0;
    int64_t hw = 0;

    while (eczas_hal_take_frame(buf, ECZAS_ADC_FRAME, &n, &hw)) {
        int mode;
        int dnr;
        int audio_pin;
        int audio_usb;
        int uac;

        if (n <= 0)
            continue;
#ifdef BOARD_ATS_MINI_V4
        {
            static uint32_t s_rms_decim;
            if ((++s_rms_decim & 7u) == 0u) {
                int32_t sum = 0;
                for (int i = 0; i < n; i++) sum += buf[i];
                int32_t mean = sum / n;
                uint64_t sq = 0;
                for (int i = 0; i < n; i++) { int32_t d = buf[i] - mean; sq += (uint64_t)(d * d); }
                /* M5: True linear RMS calibrated to 12-bit half-scale audio swing (600 counts = 100%) */
                float rms = sqrtf((float)sq / (float)n);
                uint32_t pct = (uint32_t)((rms * 100.0f) / 600.0f + 0.5f);
                if (pct > 100u) pct = 100u;
                if (pct == 0u && rms >= 6.0f) pct = 1u;
                ats_mini_update_adc_rms((uint8_t)pct);
            }
        }
#endif
        mode = __atomic_load_n(&g_cfg_mode, __ATOMIC_ACQUIRE);
        dnr = __atomic_load_n(&g_cfg_dnr, __ATOMIC_ACQUIRE);
        audio_pin = __atomic_load_n(&g_cfg_audio_pin, __ATOMIC_ACQUIRE);
        audio_usb = __atomic_load_n(&g_cfg_audio_usb, __ATOMIC_ACQUIRE);
        uac = usb_dev_uac_streaming() ? 1 : 0;

        if (g_am_dsp.mode != (eczas_rx_mode_t)mode) {
            am_radio_dsp_set_mode(&g_am_dsp, (eczas_rx_mode_t)mode);
            g_ulaw_len = 0u;
        }
        am_radio_dsp_set_dnr(&g_am_dsp, dnr);

        if (mode == ECZAS_RX_MODE_NARROWBAND || !audio_pin)
            eczas_hal_audio_pwm_set(0, 0);

        if (mode == ECZAS_RX_MODE_WIDEBAND_RADIO) {
            int i;

            for (i = 0; i < n; i++) {
                int16_t time_s = 0;
                int16_t audio_s = 0;
                int audio_ready = 0;

                am_radio_dsp_process_sample(&g_am_dsp, buf[i],
                                            &time_s, &audio_s, &audio_ready);
                buf[i] = time_s;
                if (audio_ready) {
                    /* XIAO: demodulated Polskie Radio Jedynka AM (+ optional DNR) -> UAC1 */
                    if (uac)
                        usb_dev_uac_push_8k(audio_s);
                    wifi_server_push_audio_pcm(audio_s);
                    if (audio_pin)
                        eczas_hal_audio_pwm_set(1, audio_s);
                    if (audio_usb) {
                        g_ulaw_pkt[g_ulaw_len++] = am_ulaw_encode(audio_s);
                        if (g_ulaw_len >= AM_RADIO_PACKET_SAMPLES)
                            flush_usb_audio_packet();
                    } else {
                        g_ulaw_len = 0u;
                    }
                }
            }
        }
#ifdef BOARD_ATS_MINI_V4
        else if (audio_usb || uac) {
            /* C1: ATS-Mini ADC2 runs natively at 8 kS/s — 1:1 audio without 5:1 decimation!
             * buf[] itself stays untouched: the PCSK-225 phase demodulator always gets
             * the raw IO11 samples; only the UAC1 copy is notch-filtered. */
            static ats_audio_decim_t s_ats_dec;
            static usb_notch_t s_notch;
            static int s_ats_dec_init;
            bool ssb = ats_mini_get_radio_mode() == ATS_MODE_ECZAS_SSB;
            if (!s_ats_dec_init) {
                ats_audio_decim_init(&s_ats_dec);
                usb_notch_init(&s_notch, (float)ECZAS_ADC_FS_HZ, ECZAS_NOTCH_HZ, ECZAS_NOTCH_Q);
                s_ats_dec_init = 1;
            }
            for (int i = 0; i < n; i++) {
                int16_t pcm = ats_audio_process_8k_sample(&s_ats_dec, buf[i], dnr != 0);
                if (uac) {
                    /* PCSK-225 (224 kHz USB): remove the 988.7 Hz carrier whistle for listening */
                    usb_dev_uac_push_8k(ssb ? usb_notch_process(&s_notch, pcm) : pcm);
                }
                if (audio_usb) {
                    wifi_server_push_audio_pcm(pcm);
                    g_ulaw_pkt[g_ulaw_len++] = am_ulaw_encode(pcm);
                    if (g_ulaw_len >= AM_RADIO_PACKET_SAMPLES) flush_usb_audio_packet();
                }
            }
            if (!audio_usb) g_ulaw_len = 0u;
        } else { g_ulaw_len = 0u; }
#endif

        eczas_hal_set_bias(hw - (passed + (int64_t)n));
        passed += n;
        eczas_demod_process(&g_demod, buf, (size_t)n);
        eczas_hal_maybe_fs_evt();
    }
    eczas_hal_adc_housekeeping();
}

static void dsp_task(void *arg)
{
    (void)arg;
    eczas_hal_bind_dsp_task(xTaskGetCurrentTaskHandle());
    if (eczas_hal_start_adc() != 0) {
        for (;;)
            vTaskDelay(pdMS_TO_TICKS(1000));
    }
    for (;;) {
        int resumed = 0;
        int paused = eczas_hal_dsp_service_pause(&resumed);
        if (resumed) {
            /* C3: ADC resumed after Wi-Fi pause — reset demodulator & sample counter
             * so pre-pause sample indices cannot map across the pause gap. */
            passed = 0;
            g_ulaw_len = 0u;
            (void)eczas_demod_init(&g_demod, &g_demod_cfg,
                                   enq_dcd, enq_frame, enq_stats, NULL);
            /* The re-initialised demod starts without carrier; tell app_task
             * so LED2 / dashboard DCD do not stay latched from before. */
            enq_dcd(NULL, 0, 0);
        }
        if (!paused)
            drain_adc();
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(paused ? 50 : 500));
    }
}

static int app_init_on_task(void)
{
    eczas_hal_t hal;
    eczas_app_config_t cfg;

    eczas_hal_fill(&hal);
    eczas_app_config_init(&cfg);
    /* config.h. digital stays 0: reported t0 already has the CIC/FIR
     * delay removed. Analog and prop are firmware-only macros so a
     * board calibration does not move host selftest. */
    cfg.digital_delay_us = 0;
    cfg.analog_delay_us = ECZAS_ANALOG_DELAY_US;
    cfg.prop_delay_us = ECZAS_PROP_DELAY_US;
    cfg.t0_offset_us = ECZAS_T0_OFFSET_US;
    return eczas_app_init(&g_app, &cfg, &hal);
}

static void app_task(void *arg)
{
    TaskHandle_t self = xTaskGetCurrentTaskHandle();

    (void)arg;
    __atomic_store_n(&g_app_task, self, __ATOMIC_RELEASE);
    eczas_hal_bind_app_task(self);
    if (app_init_on_task() != 0) {
        ESP_LOGE(TAG, "app init failed");
        for (;;)
            vTaskDelay(pdMS_TO_TICKS(1000));
    }
    (void)wifi_server_init();
    emit_cfg_line();
    wifi_server_emit_status();
    for (;;) {
        int64_t now;
        int64_t next;
        int spin = 0;

        poll_usb_commands();
#ifdef BOARD_ATS_MINI_V4
        poll_ats_board_requests();
        ats_sync_poll();
#else
        poll_xiao_boot_button();
#endif
        sync_wifi_time_snapshot(0);
        report_evq_drops();
        eczas_hal_diag_flush();
        /* Decode only with >= 50 ms until the edge this loop will arm. */
        drain_demod_events();
        now = eczas_hal_read_us();
        next = eczas_app_next_event_us(&g_app);
        if (next == INT64_MAX) {
            /* Nothing scheduled: block until a demod event arrives (it is
             * applied by drain_demod_events at the top of the loop) or
             * 20 ms pass. Never spin here; IDLE0 feeds the task WDT. */
            wait_demod_event(APP_IDLE_WAIT_MS);
        } else if (next > now) {
            int64_t dt = next - now;

            if (dt <= 2000) {
                spin = 1;
            } else {
                /* 1 tick = 1 ms (CONFIG_FREERTOS_HZ=1000, checked above). A
                 * block of ms ticks ends within ms ms, so >= 1.5 ms is left
                 * before next for the spin below. */
                int64_t ms = (dt - 1500) / 1000;
                int64_t drain_ms = (dt - APP_EVT_SLACK_US) / 1000;

                if (ms < 1)
                    ms = 1;
                if (ms > APP_IDLE_WAIT_MS)
                    ms = APP_IDLE_WAIT_MS;
                /* While the slack is >= 50 ms a demod event can be applied
                 * right away, so wake on it. Closer to the edge it would
                 * only stay on the queue, so sleep instead of spinning. */
                if (drain_ms >= 1)
                    wait_demod_event((int)(drain_ms < ms ? drain_ms : ms));
                else
                    vTaskDelay(pdMS_TO_TICKS((TickType_t)ms));
                now = eczas_hal_read_us();
                if (now < next && next - now <= 2000)
                    spin = 1;
            }
        }
        if (spin) {
            int64_t limit = next + 1000;

            while (eczas_hal_read_us() < next) {
                if (eczas_hal_read_us() > limit)
                    break;
            }
        }
        eczas_app_poll(&g_app);
        if (eczas_hal_nmea_pending()) {
            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2));
            eczas_hal_nmea_send();
            /* '$' has been handed to UART1. Apply events that waited
             * through the edge. The 50 ms check still applies, so a
             * late sentence cannot push the next edge. */
            drain_demod_events();
        } else {
            (void)ulTaskNotifyTake(pdTRUE, 0);
        }
        eczas_hal_diag_flush();
    }
}

static int evq_init(void)
{
    g_evq = xQueueCreateStatic(DEMOD_EVT_DEPTH, sizeof(demod_evt_t),
                               g_evq_storage, &g_evq_buf);
    if (!g_evq)
        return -1;
    return 0;
}

void app_main(void)
{
    int demod_ok;
    eczas_usb_mode_t usb_mode;

    if (eczas_hal_bringup() != 0) {
        ESP_LOGE(TAG, "timebase failed");
        return;
    }
    /* NVS-persisted Plug-and-Play USB mode (fresh flash: Monitor). */
    usb_mode = usb_dev_load_mode();
#ifdef BOARD_ATS_MINI_V4
    /* Encoder button held at power-on: always come back as Monitor. */
    if (usb_mode != USB_MODE_MONITOR && ats_mini_boot_button_held()) {
        usb_mode = USB_MODE_MONITOR;
        (void)usb_dev_save_mode(usb_mode);
    }
#else
    {
        gpio_config_t io;

        memset(&io, 0, sizeof io);
        io.pin_bit_mask = 1ULL << GPIO_NUM_0;
        io.mode = GPIO_MODE_INPUT;
        io.pull_up_en = GPIO_PULLUP_ENABLE;
        (void)gpio_config(&io);
    }
    /* Radio (UAC1) on XIAO needs the wideband LO for the Jedynka AM audio. */
    if (usb_mode_info(usb_mode)->has_uac)
        g_cfg_mode = ECZAS_RX_MODE_WIDEBAND_RADIO;
#endif
    if (usb_dev_start(usb_mode) != 0)
        ESP_LOGE(TAG, "TinyUSB start failed");
#ifdef BOARD_ATS_MINI_V4
    ats_mini_board_start();
#endif
    am_radio_dsp_init(&g_am_dsp, (eczas_rx_mode_t)g_cfg_mode);
    (void)eczas_hal_set_rx_mode((eczas_rx_mode_t)g_cfg_mode);
    if (evq_init() != 0) {
        ESP_LOGE(TAG, "event queue failed");
        return;
    }

    eczas_demod_config_init(&g_demod_cfg);
    g_demod_cfg.fs_in = ECZAS_ADC_FS_HZ;
    g_demod_cfg.f_if_hz = 988.70f;
    g_demod_cfg.acq_hz = 60.0f;
    g_demod_cfg.lpf_hz = ECZAS_LPF_DEFAULT_HZ;
    g_demod_cfg.mode = ECZAS_DEMOD_BOTH;
    demod_ok = (eczas_demod_init(&g_demod, &g_demod_cfg,
                                 enq_dcd, enq_frame, enq_stats, NULL) == 0);
    if (!demod_ok)
        ESP_LOGE(TAG, "demod init failed");

    if (xTaskCreatePinnedToCore(app_task, "app", 12288, NULL, 16, NULL, 0) != pdPASS) {
        ESP_LOGE(TAG, "app task failed");
        return;
    }
    if (demod_ok &&
        xTaskCreatePinnedToCore(dsp_task, "dsp", 40960, NULL, 18, NULL, 1) != pdPASS)
        ESP_LOGE(TAG, "dsp task failed");
    ESP_LOGI(TAG, "tasks started");
}
