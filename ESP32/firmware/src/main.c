#include "hal_esp32.h"

#include "eczas/config.h"
#include "eczas/demod.h"
#include "eczas_app/app.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stddef.h>
#include <stdint.h>

/* Demodulator state is about 40 KB (phase rings and the NCO table).
 * It stays in BSS. The dsp task stack has to cover filtered_frame's
 * sim[2400] plus refine_t0's ref[1920], about 20 KB, so the stack is 40 KB. */
static eczas_demod_t g_demod;
static eczas_app_t g_app;
static int64_t passed;

static const char *TAG = "eczas";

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

static void app_task(void *arg)
{
    (void)arg;
    eczas_hal_bind_app_task(xTaskGetCurrentTaskHandle());
    for (;;) {
        int64_t now;
        int64_t next;
        int spin = 0;

        eczas_hal_diag_flush();
        now = eczas_hal_read_us();
        next = eczas_app_next_event_us(&g_app);
        if (next != INT64_MAX && next > now) {
            int64_t dt = next - now;

            if (dt <= 2000) {
                spin = 1;
            } else {
                int64_t ms = (dt - 1500) / 1000;

                if (ms < 1)
                    ms = 1;
                if (ms > 20)
                    ms = 20;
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
        } else {
            (void)ulTaskNotifyTake(pdTRUE, 0);
        }
        eczas_hal_diag_flush();
    }
}

void app_main(void)
{
    eczas_hal_t hal;
    eczas_app_config_t cfg;
    eczas_demod_config_t dcfg;
    int demod_ok;

    if (eczas_hal_bringup() != 0) {
        ESP_LOGE(TAG, "timebase failed");
        return;
    }

    eczas_hal_fill(&hal);
    eczas_app_config_init(&cfg);
    /* config.h. digital stays 0: reported t0 already has the CIC/FIR
     * delay removed. Analog and prop are firmware-only macros so a
     * board calibration does not move host selftest. */
    cfg.digital_delay_us = 0;
    cfg.analog_delay_us = ECZAS_ANALOG_DELAY_US;
    cfg.prop_delay_us = ECZAS_PROP_DELAY_US;
    cfg.t0_offset_us = ECZAS_T0_OFFSET_US;
    if (eczas_app_init(&g_app, &cfg, &hal) != 0) {
        ESP_LOGE(TAG, "app init failed");
        return;
    }

    eczas_demod_config_init(&dcfg);
    dcfg.fs_in = 40000;
    dcfg.f_if_hz = 988.70f;
    dcfg.acq_hz = 60.0f;
    dcfg.lpf_hz = ECZAS_LPF_DEFAULT_HZ;
    dcfg.mode = ECZAS_DEMOD_BOTH;
    demod_ok = (eczas_demod_init(&g_demod, &dcfg,
                                 eczas_app_on_dcd, eczas_app_on_frame,
                                 eczas_app_on_stats, &g_app) == 0);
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
