#include "hal_esp32.h"

#include "eczas/config.h"
#include "eczas/demod.h"
#include "eczas_app/app.h"

#include "esp_log.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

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
static eczas_app_t g_app;
static int64_t passed;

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

/* dsp_task. Copy the event and return. Timeout 0: never block. */
static void enq_or_drop(const demod_evt_t *ev)
{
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

/* 1 when the next scheduled edge is at least 50 ms ahead, or when
 * nothing is scheduled. An edge that is already due is not slack. */
static int app_slack_ge_50ms(void)
{
    int64_t now = eczas_hal_read_us();
    int64_t next = eczas_app_next_event_us(&g_app);

    if (next == INT64_MAX)
        return 1;
    if (next <= now)
        return 0;
    return (next - now) >= APP_EVT_SLACK_US;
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
        if (ev.kind == DEMOD_EVT_DCD)
            eczas_app_on_dcd(&g_app, ev.dcd_on, ev.sample_q16);
        else if (ev.kind == DEMOD_EVT_FRAME)
            eczas_app_on_frame(&g_app, &ev.u.frame);
        else if (ev.kind == DEMOD_EVT_STATS)
            eczas_app_on_stats(&g_app, &ev.u.stats);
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

static void drain_adc(void)
{
    int16_t buf[ECZAS_ADC_FRAME];
    int n = 0;
    int64_t hw = 0;

    while (eczas_hal_take_frame(buf, ECZAS_ADC_FRAME, &n, &hw)) {
        if (n <= 0)
            continue;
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
        drain_adc();
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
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
    for (;;) {
        int64_t now;
        int64_t next;
        int spin = 0;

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
            /* '$' has been handed to UART2. Apply events that waited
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
    eczas_demod_config_t dcfg;
    int demod_ok;

    if (eczas_hal_bringup() != 0) {
        ESP_LOGE(TAG, "timebase failed");
        return;
    }
    if (evq_init() != 0) {
        ESP_LOGE(TAG, "event queue failed");
        return;
    }

    eczas_demod_config_init(&dcfg);
    dcfg.fs_in = 40000;
    dcfg.f_if_hz = 988.70f;
    dcfg.acq_hz = 60.0f;
    dcfg.lpf_hz = ECZAS_LPF_DEFAULT_HZ;
    dcfg.mode = ECZAS_DEMOD_BOTH;
    demod_ok = (eczas_demod_init(&g_demod, &dcfg,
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
