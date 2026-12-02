#include "hal_esp32.h"
#include "hal_math.h"
#include "lo_check.h"
#include "usb_device.h"

#include "eczas_app/diag.h"

#include "sdkconfig.h"
#if defined(ESP_PLATFORM) && (!defined(CONFIG_IDF_TARGET_ESP32S3) || !CONFIG_IDF_TARGET_ESP32S3)
#error "This firmware targets Seeed Studio XIAO ESP32-S3"
#endif
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "driver/ledc.h"
#include "driver/uart.h"
#ifdef BOARD_ATS_MINI_V4
#include "esp_adc/adc_oneshot.h"
#include "esp_private/adc_private.h"
#else
#include "esp_adc/adc_continuous.h"
#endif
#if defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG) && CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#error "TinyUSB owns the USB PHY: set CONFIG_ESP_CONSOLE_NONE=y (sdkconfig.defaults)"
#endif
#include "soc/gpio_reg.h"
#include "soc/ledc_reg.h"
#include "soc/soc.h"
#include "soc/soc_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static bool pps_on_alarm(gptimer_handle_t timer,
                         const gptimer_alarm_event_data_t *edata,
                         void *user);

/*
 * Seeed Studio XIAO ESP32-S3 HAL. Every ESP-IDF call in the receiver lives
 * in this file (Rev 2.0 KiCad 10 PCB).
 *
 * The PPS and ADC callbacks are IRAM. int64 multiply and divide in those
 * functions would call libgcc helpers that live in flash and fault when the
 * cache is off, so the callbacks only add, compare and store words through
 * the forced-inline helpers in hal_math.h. The slope is computed in double
 * on a task.
 *
 * ADC sample index is the count of target-channel samples the DMA has delivered
 * (including the warmup frames and any frame the queue dropped). The stamp
 * is the GPTimer at callback entry, which is about one sample after the last
 * conversion. sample_to_local_us maps a demod Q16 index through
 * hardware_index = demod_index + bias.
 *
 * That bias is written on the dsp task and read on the app task. An
 * int64 store on this CPU is two instructions, so the bias is two
 * 32-bit words with a sequence count, same as the regression anchors.
 *
 * adc_done drains every DMA frame straight from conv_frame_buffer and
 * adc_continuous_read() is never called. IDF 5.5.3 adc_dma_intr still
 * copies each frame into its own store ringbuf first, so that ringbuf is
 * full after two frames and on_pool_ovf would fire on every frame of a
 * healthy run. It is therefore left at the minimum size and on_pool_ovf
 * is not registered. Real sample loss is overflow_frames in our SPSC ring.
 */

#ifndef ECZAS_NMEA_BAUD
# if CONFIG_ECZAS_NMEA_BAUD_4800
#  define ECZAS_NMEA_BAUD 4800
# elif CONFIG_ECZAS_NMEA_BAUD_9600
#  define ECZAS_NMEA_BAUD 9600
# else
#  define ECZAS_NMEA_BAUD 115200
# endif
#endif

#define LO_REQUEST_HZ          225989u /* 80 MHz / (2 * 177) -> 0xB100 (IF 988.70 Hz) */
#define LO_WIDEBAND_REQUEST_HZ 215053u /* 80 MHz / (2 * 186) -> 0xBA00 (IF 9946.24 Hz) */
#define AUDIO_PWM_FREQ_HZ      312500u /* 80 MHz / 256 -> exact 8-bit ultrasonic PWM */
#define AUDIO_PWM_MID          128u

/* Seeed Studio XIAO ESP32-S3 (Rev 2.2 MAIN PCB pinout) */
#define LO_GPIO        9           /* D10 -> R15 (100R) -> 74HC4053D LO */
#define PIN_ADC        GPIO_NUM_1  /* D0  <- ADC1_CH0 (AF_OUT via R25/C16) */
#define ADC_CHAN       ADC_CHANNEL_0
#define PIN_LED1_FRM   GPIO_NUM_2  /* D1  -> LED1 FRM */
#define PIN_AUDIO_OUT  GPIO_NUM_3  /* D2  -> R34 (1k) / C31 (10n) / C32 (10u) -> J6 AUDIO_OUT */
#define PIN_LED2_DCD   GPIO_NUM_4  /* D3  -> LED2 DCD */
#define PIN_LED3_FIX   GPIO_NUM_5  /* D4  -> LED3 FIX */
#define PIN_LED4       6           /* D5  -> LED4 PPS (copy of 1PPS) */
#define PIN_PPS        7           /* D8  -> R26 (100R) -> J5.3 1PPS */
#define PIN_NMEA_TX    GPIO_NUM_43 /* D6  -> J5.2 NMEA TX */
#define PIN_NMEA_RX    GPIO_NUM_44 /* D7  -> J5.4 NMEA RX */
#define NMEA_UART_PORT UART_NUM_1
#define LEDC_MODE      LEDC_LOW_SPEED_MODE
#define ADC_OUT_FORMAT ADC_DIGI_OUTPUT_FORMAT_TYPE2

#ifdef BOARD_ATS_MINI_V4
#define ECZAS_ADC_UNIT_ENUM   ADC_UNIT_2
#define ECZAS_ADC_CHAN_ACTIVE ADC_CHANNEL_0 /* Pin 19 = GPIO11 = ADC2_CH0 */
#define ECZAS_ADC_GPIO_ACTIVE GPIO_NUM_11
#define ECZAS_ADC_SAMPLE_US   125u          /* 8 kS/s = 125 us per sample */
#if !defined(CONFIG_GPTIMER_ISR_CACHE_SAFE) || !CONFIG_GPTIMER_ISR_CACHE_SAFE || \
    !defined(CONFIG_ADC_ONESHOT_CTRL_FUNC_IN_IRAM) || !CONFIG_ADC_ONESHOT_CTRL_FUNC_IN_IRAM
#error "ATS-Mini 8 kS/s ADC2 sampler needs CONFIG_GPTIMER_ISR_CACHE_SAFE and CONFIG_ADC_ONESHOT_CTRL_FUNC_IN_IRAM"
#endif
#else
#define ECZAS_ADC_UNIT_ENUM   ADC_UNIT_1
#define ECZAS_ADC_CONV_MODE   ADC_CONV_SINGLE_UNIT_1
#define ECZAS_ADC_UNIT_BIT    0u
#define ECZAS_ADC_CHAN_ACTIVE ADC_CHAN
#define ECZAS_ADC_GPIO_ACTIVE PIN_ADC
#endif

#define PPS_PINS_MASK ((1u << PIN_PPS) | (1u << PIN_LED4))

#define ADC_SLOTS 16
#define ADC_WARMUP_FRAMES 10
#ifndef BOARD_ATS_MINI_V4
#define ADC_FRAME_BYTES ((uint32_t)ECZAS_ADC_FRAME * SOC_ADC_DIGI_RESULT_BYTES)
#endif
#define FS_EVT_SPAN_US 2000000LL
#define DROPS_EVT_MIN_US 10000000LL
#define PPS_ARM_SLACK_US 30
#define PPS_MIN_WIDTH_US 1000
#define PPS_WIDTH_DEFAULT_US 100000u
#define DIAG_CAP 8192u
#define NMEA_CAP 256u

_Static_assert(PIN_PPS < 32 && PIN_LED4 < 32,
               "PPS and LED4 must reside in GPIO bank 0 for single-write W1TS/W1TC");
#ifndef BOARD_ATS_MINI_V4
_Static_assert(SOC_ADC_DIGI_RESULT_BYTES == 4, "ESP32-S3 ADC DMA TYPE2 result is 4 bytes");
_Static_assert((ECZAS_ADC_FRAME * SOC_ADC_DIGI_RESULT_BYTES) % SOC_ADC_DIGI_DATA_BYTES_PER_CONV == 0,
               "ADC DMA frame must be a multiple of the converter word");
#endif

static const char *TAG = "eczas";

#ifndef BOARD_ATS_MINI_V4
static const gpio_num_t led_gpio[5] = {
    GPIO_NUM_NC,
    PIN_LED1_FRM,          /* LED1 FRM */
    PIN_LED2_DCD,          /* LED2 DCD */
    PIN_LED3_FIX,          /* LED3 FIX */
    (gpio_num_t)PIN_LED4   /* LED4, copy of 1PPS */
};
static int nmea_uart_ok;
static int lo_channel_ready;
static int audio_pwm_ready;
static int audio_pwm_active;
static adc_continuous_handle_t g_adc;
#else
static adc_oneshot_unit_handle_t g_adc2_oneshot;
static gptimer_handle_t g_adc2_timer;
static int g_adc2_running;
static uint32_t g_adc2_idx;
static uint8_t g_adc2_drop_frame;
static int16_t g_adc2_last_raw = 2048;
#endif

static gptimer_handle_t g_timer;
static uint32_t g_lo_hz = LO_REQUEST_HZ;

static int s_adc_pause_req;
static int s_adc_pause_ack;
static uint32_t s_timebase_epoch;

static TaskHandle_t app_task_h;
static TaskHandle_t dsp_task_h;

static portMUX_TYPE diag_mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t diag_buf[DIAG_CAP];
static size_t diag_head;
static size_t diag_tail;
static size_t diag_used;

static uint8_t nmea_buf[NMEA_CAP];
static size_t nmea_len;
static int nmea_pending;

/* NMEA USB modes: only app_task replies to an explicit command reach the CDC
 * port, everything else (STS/FRM/ATS/EVT/ESP_LOG) is dropped at the source. */
static int s_reply_window;

/* PPS phase: 0 idle, 1 rise armed, 2 high (fall armed). Task writes 0
 * and 1, the ISR writes 2 and then 0, all under s_pps_mux together with
 * the alarm itself. hal_led_set reads the phase without the lock. */
static portMUX_TYPE s_pps_mux = portMUX_INITIALIZER_UNLOCKED;
static int pps_phase;
static uint32_t pps_rise_lo;
static uint32_t pps_rise_hi;
static uint32_t pps_fall_lo;
static uint32_t pps_fall_hi;
static uint32_t pps_width_u32;
static gptimer_alarm_config_t pps_isr_alarm;

/* Hardware sample counter and the regression anchors. The ISR is the only
 * writer; tasks copy reg.r under the sequence count. */
static volatile uint32_t hw_lo;
static volatile uint32_t hw_hi;
static struct {
    uint32_t seq;
    eczas_hal_reg_t r;
} reg;

/* dsp task writes, app task reads. seq is odd while lo/hi are in flux. */
static struct {
    uint32_t seq;
    volatile uint32_t lo;
    volatile uint32_t hi;
} bias_pub;

static int16_t isr_samples[ECZAS_ADC_FRAME];
static struct {
    int16_t s[ECZAS_ADC_FRAME];
    int n;
    uint32_t hw_lo;
    uint32_t hw_hi;
} slots[ADC_SLOTS];
static uint32_t q_w;
static uint32_t q_r;

static uint32_t frames_seen;
static uint32_t empty_frames;
static uint32_t queued_frames;
static uint32_t overflow_frames;
static volatile uint32_t raw0;
static volatile uint32_t raw1;
static uint32_t raw_seen;

/* dsp task only. */
static int fs_evt_done;
static uint32_t drops_reported;
static int64_t drops_evt_us;

static void hal_diag_write(void *ctx, const uint8_t *buf, size_t n);

int eczas_hal_log_evt(const char *text)
{
    char line[160];
    int n;

    if (!text)
        return -1;
    n = eczas_diag_evt(line, sizeof line, text);
    if (n < 0)
        return -1;
    hal_diag_write(NULL, (const uint8_t *)line, (size_t)n);
    return 0;
}

int eczas_hal_diag_write_line(const char *line)
{
    size_t len;

    if (!line)
        return -1;
    len = strlen(line);
    if (len == 0u || len > DIAG_CAP)
        return -1;
    hal_diag_write(NULL, (const uint8_t *)line, len);
    return 0;
}

void eczas_hal_diag_reply_begin(void)
{
    __atomic_store_n(&s_reply_window, 1, __ATOMIC_RELEASE);
}

void eczas_hal_diag_reply_end(void)
{
    __atomic_store_n(&s_reply_window, 0, __ATOMIC_RELEASE);
}

static int diag_allowed(void)
{
    const eczas_usb_mode_info_t *mi = usb_dev_info();

    if (!mi->has_cdc)
        return 0;
    if (!mi->cdc_is_nmea)
        return 1;
    return __atomic_load_n(&s_reply_window, __ATOMIC_ACQUIRE) &&
           app_task_h != NULL && xTaskGetCurrentTaskHandle() == app_task_h;
}

static void hal_diag_write(void *ctx, const uint8_t *buf, size_t n)
{
    size_t i;

    (void)ctx;
    if (!buf || n == 0 || n > DIAG_CAP)
        return;
    if (!diag_allowed())
        return;
    portENTER_CRITICAL(&diag_mux);
    if (diag_used + n > DIAG_CAP) {
        portEXIT_CRITICAL(&diag_mux);
        return;
    }
    for (i = 0; i < n; i++) {
        diag_buf[diag_head] = buf[i];
        diag_head++;
        if (diag_head == DIAG_CAP)
            diag_head = 0;
    }
    diag_used += n;
    portEXIT_CRITICAL(&diag_mux);
}

void eczas_hal_diag_flush(void)
{
    uint8_t tmp[256];

    for (;;) {
        size_t n;
        size_t i;

        portENTER_CRITICAL(&diag_mux);
        n = diag_used;
        if (n > sizeof tmp)
            n = sizeof tmp;
        for (i = 0; i < n; i++) {
            tmp[i] = diag_buf[diag_tail];
            diag_tail++;
            if (diag_tail == DIAG_CAP)
                diag_tail = 0;
        }
        diag_used -= n;
        portEXIT_CRITICAL(&diag_mux);
        if (n == 0)
            break;
        (void)usb_dev_cdc_write(tmp, n);
    }
    usb_dev_cdc_flush();
}

#ifndef BOARD_ATS_MINI_V4
static void gpio_setup(void)
{
    gpio_num_t pins[5];
    int i;

    pins[0] = PIN_LED1_FRM;
    pins[1] = PIN_LED2_DCD;
    pins[2] = PIN_LED3_FIX;
    pins[3] = (gpio_num_t)PIN_LED4;
    pins[4] = (gpio_num_t)PIN_PPS;
    for (i = 0; i < 5; i++) {
        gpio_config_t io;
        esp_err_t err;

        memset(&io, 0, sizeof io);
        io.pin_bit_mask = 1ULL << (unsigned)pins[i];
        io.mode = GPIO_MODE_OUTPUT;
        io.pull_up_en = GPIO_PULLUP_DISABLE;
        io.pull_down_en = GPIO_PULLDOWN_DISABLE;
        io.intr_type = GPIO_INTR_DISABLE;
        err = gpio_config(&io);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "gpio %d config %d", (int)pins[i], (int)err);
        gpio_set_level(pins[i], 0);
    }
}

static void uart_setup(void)
{
    uart_config_t ucfg;
    esp_err_t err;

    memset(&ucfg, 0, sizeof ucfg);
    ucfg.baud_rate = ECZAS_NMEA_BAUD;
    ucfg.data_bits = UART_DATA_8_BITS;
    ucfg.parity = UART_PARITY_DISABLE;
    ucfg.stop_bits = UART_STOP_BITS_1;
    ucfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    ucfg.source_clk = UART_SCLK_DEFAULT;
    err = uart_driver_install(NMEA_UART_PORT, 256, 256, 0, NULL, 0);
    if (err == ESP_OK)
        err = uart_param_config(NMEA_UART_PORT, &ucfg);
    if (err == ESP_OK)
        err = uart_set_pin(NMEA_UART_PORT, PIN_NMEA_TX, PIN_NMEA_RX,
                           UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        char text[64];

        ESP_LOGE(TAG, "uart%d %d", (int)NMEA_UART_PORT, (int)err);
        snprintf(text, sizeof text, "NMEA UART%d setup failed (%d)",
                 (int)NMEA_UART_PORT, (int)err);
        eczas_hal_log_evt(text);
        return;
    }
    gpio_set_pull_mode(PIN_NMEA_RX, GPIO_PULLUP_ONLY);
    nmea_uart_ok = 1;
    ESP_LOGI(TAG, "NMEA UART%d %d 8N1 TX %d RX %d", (int)NMEA_UART_PORT,
             ECZAS_NMEA_BAUD, (int)PIN_NMEA_TX, (int)PIN_NMEA_RX);
}

int eczas_hal_set_rx_mode(eczas_rx_mode_t mode)
{
    ledc_timer_config_t timer;
    esp_err_t err_timer;
    esp_err_t err_ch = ESP_OK;
    int wideband = (mode == ECZAS_RX_MODE_WIDEBAND_RADIO) ? 1 : 0;
    uint32_t req_hz = wideband ? LO_WIDEBAND_REQUEST_HZ : LO_REQUEST_HZ;
    uint32_t conf;
    uint32_t div;
    uint32_t frac;
    uint32_t integ;
    uint32_t lim;
    uint32_t tick;
    uint32_t got;
    uint32_t hw;
    uint32_t prec;
    uint32_t duty_res;

    memset(&timer, 0, sizeof timer);
    timer.speed_mode = LEDC_MODE;
    timer.duty_resolution = LEDC_TIMER_1_BIT;
    timer.timer_num = LEDC_TIMER_0;
    timer.freq_hz = req_hz;
    timer.clk_cfg = LEDC_USE_APB_CLK;
    err_timer = ledc_timer_config(&timer);

    if (!lo_channel_ready) {
        ledc_channel_config_t ch;

        memset(&ch, 0, sizeof ch);
        ch.gpio_num = LO_GPIO;
        ch.speed_mode = LEDC_MODE;
        ch.channel = LEDC_CHANNEL_0;
        ch.intr_type = LEDC_INTR_DISABLE;
        ch.timer_sel = LEDC_TIMER_0;
        ch.duty = 1; /* 1-bit timer: high for 1 of 2 counts */
        ch.hpoint = 0;
        err_ch = ledc_channel_config(&ch);
        if (err_ch == ESP_OK)
            lo_channel_ready = 1;
    } else {
        err_ch = ledc_set_duty(LEDC_MODE, LEDC_CHANNEL_0, 1);
        if (err_ch == ESP_OK)
            err_ch = ledc_update_duty(LEDC_MODE, LEDC_CHANNEL_0);
    }

    conf = REG_READ(LEDC_LSTIMER0_CONF_REG);
    div = (conf >> LEDC_CLK_DIV_LSTIMER0_S) & LEDC_CLK_DIV_LSTIMER0_V;
    lim = (conf >> LEDC_LSTIMER0_DUTY_RES_S) & LEDC_LSTIMER0_DUTY_RES_V;
    tick = ((((REG_READ(LEDC_CONF_REG) >> LEDC_APB_CLK_SEL_S) &
              LEDC_APB_CLK_SEL_V) == 1u) ? 1u : 0u);
    frac = div & 0xFFu;
    integ = div >> 8;
    /* ESP-IDF 5.5.3 writes LEDC_TIMER_n_BIT straight into the duty_res field. */
    duty_res = lim;
    got = ledc_get_freq(LEDC_MODE, LEDC_TIMER_0);
    prec = (lim < 16u) ? (1u << lim) : 0u;
    hw = 0;
    if (frac == 0u && integ != 0u && prec != 0u)
        hw = 80000000u / (integ * prec);

    __atomic_store_n(&g_lo_hz, wideband ? 215054u : 225989u, __ATOMIC_RELEASE);

    ESP_LOGI(TAG,
             "LO mode=%s conf=0x%08lx div=0x%08lx integ=%lu frac=%lu lim=%lu tick=%lu get_freq=%lu hw=%lu",
             wideband ? "radio" : "time",
             (unsigned long)conf, (unsigned long)div, (unsigned long)integ,
             (unsigned long)frac, (unsigned long)lim, (unsigned long)tick,
             (unsigned long)got, (unsigned long)hw);

    if (err_timer != ESP_OK || err_ch != ESP_OK ||
        lo_divider_ok_for_mode(wideband, div, duty_res, tick) == 0) {
        char text[160];

        snprintf(text, sizeof text,
                 "LO mode=%s timer %d channel %d div 0x%08lx duty %lu tick %lu",
                 wideband ? "radio" : "time",
                 (int)err_timer, (int)err_ch,
                 (unsigned long)div, (unsigned long)duty_res,
                 (unsigned long)tick);
        eczas_hal_log_evt(text);
        return -1;
    }
    return 0;
}

static void audio_pwm_setup(void)
{
    ledc_timer_config_t timer;
    ledc_channel_config_t ch;
    esp_err_t err_t;
    esp_err_t err_c;

    memset(&timer, 0, sizeof timer);
    timer.speed_mode = LEDC_MODE;
    timer.duty_resolution = LEDC_TIMER_8_BIT;
    timer.timer_num = LEDC_TIMER_1;
    timer.freq_hz = AUDIO_PWM_FREQ_HZ;
    timer.clk_cfg = LEDC_USE_APB_CLK;
    err_t = ledc_timer_config(&timer);

    memset(&ch, 0, sizeof ch);
    ch.gpio_num = (int)PIN_AUDIO_OUT;
    ch.speed_mode = LEDC_MODE;
    ch.channel = LEDC_CHANNEL_1;
    ch.intr_type = LEDC_INTR_DISABLE;
    ch.timer_sel = LEDC_TIMER_1;
    ch.duty = AUDIO_PWM_MID;
    ch.hpoint = 0;
    err_c = ledc_channel_config(&ch);

    if (err_t != ESP_OK || err_c != ESP_OK) {
        ESP_LOGE(TAG, "audio pwm timer %d ch %d", (int)err_t, (int)err_c);
        return;
    }
    audio_pwm_ready = 1;
    audio_pwm_active = 0;
    ESP_LOGI(TAG, "Audio PWM GPIO%d 8-bit %lu Hz (LEDC_TIMER_1/CH1)",
             (int)PIN_AUDIO_OUT, (unsigned long)AUDIO_PWM_FREQ_HZ);
}

void eczas_hal_audio_pwm_set(int enabled, int16_t pcm_sample)
{
    uint32_t duty;

    if (!audio_pwm_ready)
        return;
    if (!enabled) {
        if (audio_pwm_active) {
            (void)ledc_set_duty(LEDC_MODE, LEDC_CHANNEL_1, AUDIO_PWM_MID);
            (void)ledc_update_duty(LEDC_MODE, LEDC_CHANNEL_1);
            audio_pwm_active = 0;
        }
        return;
    }
    duty = (uint32_t)(((int32_t)pcm_sample + 32768) >> 8);
    if (duty > 255u)
        duty = 255u;
    (void)ledc_set_duty(LEDC_MODE, LEDC_CHANNEL_1, duty);
    (void)ledc_update_duty(LEDC_MODE, LEDC_CHANNEL_1);
    audio_pwm_active = 1;
}

static void lo_setup(void)
{
    (void)eczas_hal_set_rx_mode(ECZAS_RX_MODE_NARROWBAND);
}
#else
int eczas_hal_set_rx_mode(eczas_rx_mode_t mode)
{
    (void)mode;
    return 0;
}

void eczas_hal_audio_pwm_set(int enabled, int16_t pcm_sample)
{
    (void)enabled;
    (void)pcm_sample;
}
#endif

uint32_t eczas_hal_get_lo_hz(void)
{
    return __atomic_load_n(&g_lo_hz, __ATOMIC_ACQUIRE);
}

int eczas_hal_usb_read_cmd(char *buf, size_t cap)
{
    static char line[300];
    static size_t len;
    static uint8_t rx[64];
    static size_t rx_n;
    static size_t rx_pos;

    if (!buf || cap < 2u)
        return 0;
    for (;;) {
        uint8_t ch;

        if (rx_pos >= rx_n) {
            rx_pos = 0u;
            rx_n = usb_dev_cdc_read(rx, sizeof rx);
            if (rx_n == 0u)
                break;
        }
        ch = rx[rx_pos++];
        if (ch == '\r' || ch == '\n') {
            if (len > 0u) {
                size_t copy = len < (cap - 1u) ? len : (cap - 1u);

                memcpy(buf, line, copy);
                buf[copy] = '\0';
                len = 0u;
                return 1;
            }
        } else if (ch >= 0x20u && ch < 0x7Fu) {
            if (len + 1u < sizeof line)
                line[len++] = (char)ch;
        }
    }
    return 0;
}

static int timer_setup(void)
{
    gptimer_config_t cfg;
    gptimer_event_callbacks_t cbs;
    esp_err_t err;
    uint32_t res = 0;

    memset(&cfg, 0, sizeof cfg);
    cfg.clk_src = GPTIMER_CLK_SRC_DEFAULT;
    cfg.direction = GPTIMER_COUNT_UP;
    cfg.resolution_hz = 1000000;
    cfg.intr_priority = 3;
    err = gptimer_new_timer(&cfg, &g_timer);
    if (err != ESP_OK) {
        cfg.intr_priority = 0;
        err = gptimer_new_timer(&cfg, &g_timer);
    }
    if (err != ESP_OK || !g_timer) {
        ESP_LOGE(TAG, "gptimer new %d", (int)err);
        return -1;
    }

    memset(&cbs, 0, sizeof cbs);
    cbs.on_alarm = pps_on_alarm;
    err = gptimer_register_event_callbacks(g_timer, &cbs, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "gptimer callback %d", (int)err);
        return -1;
    }
    err = gptimer_enable(g_timer);
    if (err == ESP_OK)
        err = gptimer_set_raw_count(g_timer, 0);
    if (err == ESP_OK)
        err = gptimer_start(g_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "gptimer start %d", (int)err);
        return -1;
    }
    if (gptimer_get_resolution(g_timer, &res) != ESP_OK || res != 1000000u) {
        char text[64];

        snprintf(text, sizeof text, "gptimer resolution %lu", (unsigned long)res);
        eczas_hal_log_evt(text);
        ESP_LOGE(TAG, "gptimer resolution %lu", (unsigned long)res);
    }
    return 0;
}

int eczas_hal_bringup(void)
{
    memset(&pps_isr_alarm, 0, sizeof pps_isr_alarm);
#ifndef BOARD_ATS_MINI_V4
    gpio_setup();
#endif
    if (timer_setup() != 0)
        return -1;
#ifndef BOARD_ATS_MINI_V4
    uart_setup();
    lo_setup();
    audio_pwm_setup();
#endif
    return 0;
}

int64_t eczas_hal_read_us(void)
{
    union {
        uint64_t u;
        uint32_t w[2];
    } parts;

    parts.w[0] = 0;
    parts.w[1] = 0;
    if (!g_timer)
        return 0;
    if (gptimer_get_raw_count(g_timer, &parts.u) != ESP_OK)
        return 0;
    return (int64_t)parts.u;
}

static int64_t hal_now_us(void *ctx)
{
    (void)ctx;
    return eczas_hal_read_us();
}

void eczas_hal_bind_app_task(void *task)
{
    __atomic_store_n(&app_task_h, (TaskHandle_t)task, __ATOMIC_RELEASE);
}

void eczas_hal_bind_dsp_task(void *task)
{
    __atomic_store_n(&dsp_task_h, (TaskHandle_t)task, __ATOMIC_RELEASE);
}

static void IRAM_ATTR pins_pulse(int high)
{
#ifndef BOARD_ATS_MINI_V4
    if (high)
        REG_WRITE(GPIO_OUT_W1TS_REG, PPS_PINS_MASK);
    else
        REG_WRITE(GPIO_OUT_W1TC_REG, PPS_PINS_MASK);
#else
    (void)high;
#endif
}

static void IRAM_ATTR alarm_words(uint32_t lo, uint32_t hi)
{
    volatile uint32_t *p = (volatile uint32_t *)&pps_isr_alarm.alarm_count;

    p[0] = lo;
    p[1] = hi;
}

/* Rise: pins high, arm the fall, wake the app task. Fall: pins low, disarm.
 * No malloc, no UART, no printf. The compares are 32-bit word pairs so
 * this stays off libgcc. s_pps_mux makes the phase, the edge words and the
 * alarm one unit against hal_pps_schedule on either core. */
static bool IRAM_ATTR pps_on_alarm(gptimer_handle_t timer,
                                   const gptimer_alarm_event_data_t *edata,
                                   void *user)
{
    int phase;
    int rose = 0;
    uint32_t now_lo = 0;
    uint32_t now_hi = 0;
    BaseType_t hp = pdFALSE;

    (void)user;
    if (edata) {
        const volatile uint32_t *p = (const volatile uint32_t *)&edata->count_value;

        now_lo = p[0];
        now_hi = p[1];
    }
    portENTER_CRITICAL_ISR(&s_pps_mux);
    phase = __atomic_load_n(&pps_phase, __ATOMIC_ACQUIRE);
    if (phase == 1) {
        uint32_t fall_lo = pps_fall_lo;
        uint32_t fall_hi = pps_fall_hi;
        uint32_t width = pps_width_u32;
        uint32_t soon_lo = now_lo;
        uint32_t soon_hi = now_hi;

        /* An event latched before hal_pps_schedule re-armed: the new
         * rise is still ahead and its alarm is still enabled. */
        if (eczas_u64_split_lt(now_lo, now_hi, pps_rise_lo, pps_rise_hi)) {
            portEXIT_CRITICAL_ISR(&s_pps_mux);
            return false;
        }
        pins_pulse(1);
        if (width < (uint32_t)PPS_MIN_WIDTH_US)
            width = PPS_WIDTH_DEFAULT_US;
        eczas_u64_split_add(&soon_lo, &soon_hi, (uint32_t)PPS_MIN_WIDTH_US);
        if (eczas_u64_split_lt(fall_lo, fall_hi, soon_lo, soon_hi)) {
            fall_lo = now_lo;
            fall_hi = now_hi;
            eczas_u64_split_add(&fall_lo, &fall_hi, width);
        }
        __atomic_store_n(&pps_phase, 2, __ATOMIC_RELEASE);
        alarm_words(fall_lo, fall_hi);
        gptimer_set_alarm_action(timer, &pps_isr_alarm);
        rose = 1;
    } else {
        pins_pulse(0);
        __atomic_store_n(&pps_phase, 0, __ATOMIC_RELEASE);
        gptimer_set_alarm_action(timer, NULL);
    }
    portEXIT_CRITICAL_ISR(&s_pps_mux);
    if (rose) {
        TaskHandle_t task = __atomic_load_n(&app_task_h, __ATOMIC_ACQUIRE);

        if (task)
            vTaskNotifyGiveFromISR(task, &hp);
    }
    return hp == pdTRUE;
}

static int pps_read_now(int64_t *now)
{
    union {
        uint64_t u;
        uint32_t w[2];
    } parts;

    parts.w[0] = 0;
    parts.w[1] = 0;
    if (gptimer_get_raw_count(g_timer, &parts.u) != ESP_OK)
        return -1;
    *now = (int64_t)parts.u;
    return 0;
}

/* Disarm whatever is pending first (a rise from an earlier schedule, or
 * the fall of a pulse that is still high after a STEP), then publish the
 * new edges and arm the rise, all under s_pps_mux. If the rise alarm is
 * already behind the counter when the lock drops and the ISR has not
 * taken it, re-plan from the new now (at most three tries). */
static void hal_pps_schedule(void *ctx, int64_t rise, int64_t width)
{
    gptimer_alarm_config_t cfg;
    int attempt;

    (void)ctx;
    if (!g_timer)
        return;
    if (width < 1)
        width = (int64_t)PPS_WIDTH_DEFAULT_US;
    if (width > 2000000)
        width = 2000000;

    memset(&cfg, 0, sizeof cfg);
    for (attempt = 0; attempt < 3; attempt++) {
        int64_t now = 0;
        int64_t arm_rise = 0;
        int64_t arm_fall = 0;
        esp_err_t err;

        portENTER_CRITICAL(&s_pps_mux);
        if (attempt == 0) {
            int was_high = __atomic_load_n(&pps_phase, __ATOMIC_RELAXED) == 2;

            (void)gptimer_set_alarm_action(g_timer, NULL);
            __atomic_store_n(&pps_phase, 0, __ATOMIC_RELEASE);
            if (was_high)
                pins_pulse(0);
        } else if (__atomic_load_n(&pps_phase, __ATOMIC_ACQUIRE) != 1) {
            /* The ISR took the rise. */
            portEXIT_CRITICAL(&s_pps_mux);
            return;
        }
        if (pps_read_now(&now) != 0) {
            __atomic_store_n(&pps_phase, 0, __ATOMIC_RELEASE);
            (void)gptimer_set_alarm_action(g_timer, NULL);
            portEXIT_CRITICAL(&s_pps_mux);
            return;
        }
        eczas_pps_plan_edges(now, rise, width, PPS_ARM_SLACK_US, PPS_MIN_WIDTH_US,
                             &arm_rise, &arm_fall);
        pps_rise_lo = (uint32_t)(uint64_t)arm_rise;
        pps_rise_hi = (uint32_t)((uint64_t)arm_rise >> 32);
        pps_fall_lo = (uint32_t)(uint64_t)arm_fall;
        pps_fall_hi = (uint32_t)((uint64_t)arm_fall >> 32);
        pps_width_u32 = (uint32_t)(arm_fall - arm_rise);
        cfg.alarm_count = (uint64_t)arm_rise;
        __atomic_store_n(&pps_phase, 1, __ATOMIC_RELEASE);
        err = gptimer_set_alarm_action(g_timer, &cfg);
        if (err != ESP_OK)
            __atomic_store_n(&pps_phase, 0, __ATOMIC_RELEASE);
        portEXIT_CRITICAL(&s_pps_mux);
        if (err != ESP_OK)
            return;
        if (pps_read_now(&now) != 0 || now < arm_rise)
            return;
    }
}

/* LED4 is driven with 1PPS by pps_on_alarm (PPS_PINS_MASK). While a
 * hardware pulse is armed or high, the app's LED4 writes are dropped so
 * GPIO6 (D5) does not lead GPIO7 (D8) by the arm slack. */
static void hal_led_set(void *ctx, int id, int on)
{
    (void)ctx;
#ifndef BOARD_ATS_MINI_V4
    if (id < ECZAS_LED_FRM || id > ECZAS_LED_PPS)
        return;
    if (id == ECZAS_LED_PPS && __atomic_load_n(&pps_phase, __ATOMIC_ACQUIRE) != 0)
        return;
    gpio_set_level(led_gpio[id], on ? 1 : 0);
#else
    (void)id;
    (void)on;
#endif
}

static void hal_nmea_write(void *ctx, const uint8_t *buf, size_t n)
{
    (void)ctx;
    if (!buf || n == 0 || n > NMEA_CAP)
        return;
    memcpy(nmea_buf, buf, n);
    nmea_len = n;
    nmea_pending = 1;
}

int eczas_hal_nmea_pending(void)
{
    return nmea_pending;
}

void eczas_hal_nmea_send(void)
{
    if (!nmea_pending || nmea_len == 0)
        return;
#ifndef BOARD_ATS_MINI_V4
    if (nmea_uart_ok)
        uart_write_bytes(NMEA_UART_PORT, nmea_buf, nmea_len);
#endif
    if (usb_dev_info()->cdc_is_nmea) {
        /* $GPZDA (valid fix only) + $GPRMC on the Plug-and-Play time port. */
        uint8_t usb_buf[NMEA_CAP + 48u];
        size_t z = usb_nmea_zda_from_rmc((const char *)nmea_buf, nmea_len,
                                         (char *)usb_buf, sizeof usb_buf);

        if (z + nmea_len <= sizeof usb_buf) {
            memcpy(usb_buf + z, nmea_buf, nmea_len);
            usb_dev_cdc_write_nmea(usb_buf, z + nmea_len);
        }
    }
    nmea_pending = 0;
}

static void IRAM_ATTR hw_add(uint32_t add)
{
    uint32_t lo = hw_lo;
    uint32_t hi = hw_hi;

    eczas_u64_split_add(&lo, &hi, add);
    hw_hi = hi;
    hw_lo = lo;
}

static void IRAM_ATTR reg_push(int64_t n, int64_t t)
{
    uint32_t seq = __atomic_load_n(&reg.seq, __ATOMIC_RELAXED);

    __atomic_store_n(&reg.seq, seq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    eczas_hal_reg_push(&reg.r, n, t);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&reg.seq, seq + 2u, __ATOMIC_RELEASE);
}

static void IRAM_ATTR timer_words(uint32_t *lo, uint32_t *hi)
{
    union {
        uint64_t u;
        uint32_t w[2];
    } parts;

    parts.w[0] = 0;
    parts.w[1] = 0;
    if (g_timer)
        gptimer_get_raw_count(g_timer, &parts.u);
    *lo = parts.w[0];
    *hi = parts.w[1];
}

#ifdef BOARD_ATS_MINI_V4
/* ATS-Mini V4: ESP-IDF 5.5.3 rejects ADC2 continuous DMA (and ESP32-S3 silicon
 * errata ADC-183 makes ADC2 DMA unreliable). Sample GPIO11 (ADC2_CH0) at
 * exact 8 kS/s (125 us GPTimer auto-reload) using IRAM-safe RTC oneshot reads
 * and accumulate 80-sample (10 ms) frames into the SPSC ring. */
static bool IRAM_ATTR adc2_sample_on_alarm(gptimer_handle_t timer,
                                           const gptimer_alarm_event_data_t *edata,
                                           void *user)
{
    int raw = 0;
    uint32_t idx;
    uint32_t w;
    uint32_t r;
    uint32_t next;
    int16_t sample;

    (void)timer;
    (void)edata;
    (void)user;

    if (g_adc2_oneshot &&
        adc_oneshot_read_isr(g_adc2_oneshot, ECZAS_ADC_CHAN_ACTIVE, &raw) == ESP_OK) {
        sample = (int16_t)(raw & 0x0FFFu);
        g_adc2_last_raw = sample;
    } else {
        sample = g_adc2_last_raw;
    }

    idx = g_adc2_idx;
    if (idx == 0u) {
        w = __atomic_load_n(&q_w, __ATOMIC_RELAXED);
        r = __atomic_load_n(&q_r, __ATOMIC_ACQUIRE);
        next = (w + 1u) % ADC_SLOTS;
        g_adc2_drop_frame = (next == r) ? 1u : 0u;
        if (__atomic_load_n(&raw_seen, __ATOMIC_RELAXED) == 0u)
            raw0 = (uint32_t)(uint16_t)sample;
    } else {
        w = __atomic_load_n(&q_w, __ATOMIC_RELAXED);
        next = (w + 1u) % ADC_SLOTS;
        if (idx == 1u && __atomic_load_n(&raw_seen, __ATOMIC_RELAXED) == 0u) {
            raw1 = (uint32_t)(uint16_t)sample;
            __atomic_store_n(&raw_seen, 1u, __ATOMIC_RELEASE);
        }
    }

    if (g_adc2_drop_frame)
        isr_samples[idx] = sample;
    else
        slots[w].s[idx] = sample;

    idx++;
    if (idx < (uint32_t)ECZAS_ADC_FRAME) {
        g_adc2_idx = idx;
        return false;
    }

    g_adc2_idx = 0u;
    {
        uint32_t t_lo = 0;
        uint32_t t_hi = 0;
        uint32_t seen;
        BaseType_t hp = pdFALSE;
        TaskHandle_t task;

        timer_words(&t_lo, &t_hi);
        seen = __atomic_fetch_add(&frames_seen, 1u, __ATOMIC_RELAXED) + 1u;
        hw_add((uint32_t)ECZAS_ADC_FRAME);
        if (seen <= (uint32_t)ADC_WARMUP_FRAMES)
            return false;
        reg_push(eczas_u64_join(hw_lo, hw_hi), eczas_u64_join(t_lo, t_hi));
        if (g_adc2_drop_frame) {
            __atomic_fetch_add(&overflow_frames, 1u, __ATOMIC_RELAXED);
            return false;
        }
        slots[w].n = ECZAS_ADC_FRAME;
        slots[w].hw_lo = hw_lo;
        slots[w].hw_hi = hw_hi;
        __atomic_store_n(&q_w, next, __ATOMIC_RELEASE);
        __atomic_fetch_add(&queued_frames, 1u, __ATOMIC_RELAXED);
        task = __atomic_load_n(&dsp_task_h, __ATOMIC_ACQUIRE);
        if (task)
            vTaskNotifyGiveFromISR(task, &hp);
        return hp == pdTRUE;
    }
}

int eczas_hal_start_adc(void)
{
    esp_err_t err;

    if (g_adc2_running)
        return 0;

    if (!g_adc2_oneshot) {
        adc_oneshot_unit_init_cfg_t ucfg;

        memset(&ucfg, 0, sizeof ucfg);
        ucfg.unit_id = ECZAS_ADC_UNIT_ENUM;
        ucfg.ulp_mode = ADC_ULP_MODE_DISABLE;
        err = adc_oneshot_new_unit(&ucfg, &g_adc2_oneshot);
        if (err != ESP_OK || !g_adc2_oneshot) {
            g_adc2_oneshot = NULL;
            ESP_LOGE(TAG, "adc2 oneshot new_unit %d", (int)err);
            eczas_hal_log_evt("adc2 oneshot unit failed");
            return -1;
        }
    }

    /* Re-applied on every (re)start: the Wi-Fi PHY shares SAR ADC2 while the
     * sampler is paused, so do not trust the channel attenuation it left. */
    {
        adc_oneshot_chan_cfg_t ccfg;

        memset(&ccfg, 0, sizeof ccfg);
        ccfg.atten = ADC_ATTEN_DB_12;
        ccfg.bitwidth = ADC_BITWIDTH_12;
        err = adc_oneshot_config_channel(g_adc2_oneshot, ECZAS_ADC_CHAN_ACTIVE, &ccfg);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "adc2 oneshot config_channel %d", (int)err);
            eczas_hal_log_evt("adc2 oneshot channel failed");
            return -1;
        }
    }

    if (!g_adc2_timer) {
        gptimer_config_t tcfg;
        gptimer_event_callbacks_t cbs;
        gptimer_alarm_config_t acfg;

        memset(&tcfg, 0, sizeof tcfg);
        tcfg.clk_src = GPTIMER_CLK_SRC_DEFAULT;
        tcfg.direction = GPTIMER_COUNT_UP;
        tcfg.resolution_hz = 1000000;
        tcfg.intr_priority = 0;
        err = gptimer_new_timer(&tcfg, &g_adc2_timer);
        if (err != ESP_OK || !g_adc2_timer) {
            g_adc2_timer = NULL;
            ESP_LOGE(TAG, "adc2 gptimer new %d", (int)err);
            eczas_hal_log_evt("adc2 timer failed");
            return -1;
        }

        memset(&cbs, 0, sizeof cbs);
        cbs.on_alarm = adc2_sample_on_alarm;
        err = gptimer_register_event_callbacks(g_adc2_timer, &cbs, NULL);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "adc2 gptimer cbs %d", (int)err);
            return -1;
        }

        memset(&acfg, 0, sizeof acfg);
        acfg.alarm_count = ECZAS_ADC_SAMPLE_US;
        acfg.reload_count = 0;
        acfg.flags.auto_reload_on_alarm = true;
        err = gptimer_set_alarm_action(g_adc2_timer, &acfg);
        if (err == ESP_OK)
            err = gptimer_enable(g_adc2_timer);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "adc2 gptimer enable %d", (int)err);
            return -1;
        }
    }

    g_adc2_idx = 0u;
    g_adc2_drop_frame = 0u;
    (void)gptimer_set_raw_count(g_adc2_timer, 0);
    err = gptimer_start(g_adc2_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc2 gptimer start %d", (int)err);
        eczas_hal_log_evt("adc2 timer start failed");
        return -1;
    }
    g_adc2_running = 1;
    ESP_LOGI(TAG, "ADC2 ch%d GPIO%d RTC oneshot 8 kHz frame %d",
             (int)ECZAS_ADC_CHAN_ACTIVE, (int)ECZAS_ADC_GPIO_ACTIVE,
             ECZAS_ADC_FRAME);
    return 0;
}

void eczas_hal_stop_adc(void)
{
    if (!g_adc2_running)
        return;
    if (g_adc2_timer)
        (void)gptimer_stop(g_adc2_timer);
    g_adc2_running = 0;
    g_adc2_idx = 0u;
    g_adc2_drop_frame = 0u;
    ESP_LOGI(TAG, "ADC2 timer paused");
}

#else /* Seeed Studio XIAO ESP32-S3: 40 kS/s ADC1 continuous DMA */

/* TYPE2 (ESP32-S3, 4 bytes): bits [11:0] data, [12] rsv, [16:13] channel, [17] unit (0=ADC1). */
static int IRAM_ATTR parse_adc_ch(const uint8_t *buf, uint32_t nbytes, int16_t *out, int cap)
{
    uint32_t step = SOC_ADC_DIGI_RESULT_BYTES;
    uint32_t i;
    int n = 0;

    if (step < 4u)
        step = 4u;
    for (i = 0; i + step <= nbytes && n < cap; i += step) {
        uint32_t raw = (uint32_t)buf[i] |
                       ((uint32_t)buf[i + 1] << 8) |
                       ((uint32_t)buf[i + 2] << 16) |
                       ((uint32_t)buf[i + 3] << 24);
        uint32_t unit = (raw >> 17) & 0x1u;
        uint32_t chan = (raw >> 13) & 0xFu;

        if (unit == ECZAS_ADC_UNIT_BIT && chan == (uint32_t)ECZAS_ADC_CHAN_ACTIVE)
            out[n++] = (int16_t)(raw & 0x0FFFu);
    }
    return n;
}

static bool IRAM_ATTR adc_done(adc_continuous_handle_t handle,
                               const adc_continuous_evt_data_t *edata,
                               void *user)
{
    uint32_t t_lo = 0;
    uint32_t t_hi = 0;
    uint32_t seen;
    uint32_t w;
    uint32_t r;
    uint32_t next;
    int n;
    BaseType_t hp = pdFALSE;
    TaskHandle_t task;

    (void)handle;
    (void)user;
    timer_words(&t_lo, &t_hi);
    seen = __atomic_fetch_add(&frames_seen, 1u, __ATOMIC_RELAXED) + 1u;
    if (!edata || !edata->conv_frame_buffer || edata->size < SOC_ADC_DIGI_RESULT_BYTES) {
        __atomic_fetch_add(&empty_frames, 1u, __ATOMIC_RELAXED);
        return false;
    }
    if (__atomic_load_n(&raw_seen, __ATOMIC_RELAXED) == 0u &&
        edata->size >= 2u * SOC_ADC_DIGI_RESULT_BYTES) {
        const uint8_t *b = edata->conv_frame_buffer;

        raw0 = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
               ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
        raw1 = (uint32_t)b[4] | ((uint32_t)b[5] << 8) |
               ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24);
        __atomic_store_n(&raw_seen, 1u, __ATOMIC_RELEASE);
    }
    /* Parse straight into the free slot. A second copy is what made gcc
     * emit memcpy, and that call is not IRAM-safe. */
    w = __atomic_load_n(&q_w, __ATOMIC_RELAXED);
    r = __atomic_load_n(&q_r, __ATOMIC_ACQUIRE);
    next = (w + 1u) % ADC_SLOTS;
    n = parse_adc_ch(edata->conv_frame_buffer, edata->size,
                     next == r ? isr_samples : slots[w].s, ECZAS_ADC_FRAME);
    if (n <= 0) {
        __atomic_fetch_add(&empty_frames, 1u, __ATOMIC_RELAXED);
        return false;
    }
    hw_add((uint32_t)n);
    if (seen <= (uint32_t)ADC_WARMUP_FRAMES)
        return false;
    reg_push(eczas_u64_join(hw_lo, hw_hi), eczas_u64_join(t_lo, t_hi));
    if (next == r) {
        __atomic_fetch_add(&overflow_frames, 1u, __ATOMIC_RELAXED);
        return false;
    }
    slots[w].n = n;
    slots[w].hw_lo = hw_lo;
    slots[w].hw_hi = hw_hi;
    __atomic_store_n(&q_w, next, __ATOMIC_RELEASE);
    __atomic_fetch_add(&queued_frames, 1u, __ATOMIC_RELAXED);
    task = __atomic_load_n(&dsp_task_h, __ATOMIC_ACQUIRE);
    if (task)
        vTaskNotifyGiveFromISR(task, &hp);
    return hp == pdTRUE;
}

static void adc_fail(const char *what, esp_err_t err)
{
    char text[64];

    ESP_LOGE(TAG, "adc %s %d", what, (int)err);
    snprintf(text, sizeof text, "adc %s failed (%d)", what, (int)err);
    eczas_hal_log_evt(text);
    /* Release the handle so a later eczas_hal_start_adc can retry. */
    if (g_adc) {
        (void)adc_continuous_deinit(g_adc);
        g_adc = NULL;
    }
}

int eczas_hal_start_adc(void)
{
    adc_continuous_handle_cfg_t hcfg;
    adc_continuous_config_t cfg;
    adc_digi_pattern_config_t pattern;
    adc_continuous_evt_cbs_t cbs;
    esp_err_t err;

    if (g_adc)
        return 0;

    memset(&hcfg, 0, sizeof hcfg);
    /* IDF's store ringbuf is not read (see the top of this file). Two
     * frames is the smallest size that still holds a whole DMA frame. */
    hcfg.max_store_buf_size = 2u * ADC_FRAME_BYTES;
    hcfg.conv_frame_size = ADC_FRAME_BYTES;
    err = adc_continuous_new_handle(&hcfg, &g_adc);
    if (err != ESP_OK || !g_adc) {
        g_adc = NULL;
        adc_fail("handle", err);
        return -1;
    }

    memset(&pattern, 0, sizeof pattern);
    pattern.atten = ADC_ATTEN_DB_12;
    pattern.channel = ECZAS_ADC_CHAN_ACTIVE;
    pattern.unit = ECZAS_ADC_UNIT_ENUM;
    pattern.bit_width = ADC_BITWIDTH_12;
    memset(&cfg, 0, sizeof cfg);
    cfg.pattern_num = 1;
    cfg.adc_pattern = &pattern;
    cfg.sample_freq_hz = ECZAS_ADC_FS_HZ;
    cfg.conv_mode = ECZAS_ADC_CONV_MODE;
    cfg.format = ADC_OUT_FORMAT;
    err = adc_continuous_config(g_adc, &cfg);
    if (err != ESP_OK) {
        adc_fail("config", err);
        return -1;
    }

    memset(&cbs, 0, sizeof cbs);
    cbs.on_conv_done = adc_done;
    cbs.on_pool_ovf = NULL;
    err = adc_continuous_register_event_callbacks(g_adc, &cbs, NULL);
    if (err != ESP_OK) {
        adc_fail("callback", err);
        return -1;
    }
    adc_continuous_flush_pool(g_adc);
    err = adc_continuous_start(g_adc);
    if (err != ESP_OK) {
        adc_fail("start", err);
        return -1;
    }
    ESP_LOGI(TAG, "ADC%d ch%d GPIO%d 40 kHz frame %d",
             (int)ECZAS_ADC_UNIT_BIT + 1, (int)ECZAS_ADC_CHAN_ACTIVE,
             (int)ECZAS_ADC_GPIO_ACTIVE, ECZAS_ADC_FRAME);
    return 0;
}

void eczas_hal_stop_adc(void)
{
    if (!g_adc)
        return;
    (void)adc_continuous_stop(g_adc);
    (void)adc_continuous_deinit(g_adc);
    g_adc = NULL;
    ESP_LOGI(TAG, "ADC stopped");
}
#endif

/* Reset the SPSC ring, warmup counter, hardware sample counter, and
 * sample-to-time regression cleanly, and start a new timebase epoch. Must
 * ONLY be called on dsp_task while the ADC ISR is stopped so no concurrent
 * ISR updates reg.r or hw_lo/hi. */
static void hal_reset_timebase(void)
{
    uint32_t seq;
    uint32_t w = __atomic_load_n(&q_w, __ATOMIC_ACQUIRE);

    __atomic_store_n(&q_r, w, __ATOMIC_RELEASE);
    __atomic_store_n(&frames_seen, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&empty_frames, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&queued_frames, 0u, __ATOMIC_RELAXED);
    hw_lo = 0u;
    hw_hi = 0u;

    seq = __atomic_load_n(&reg.seq, __ATOMIC_RELAXED);
    __atomic_store_n(&reg.seq, seq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    eczas_hal_reg_init(&reg.r);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&reg.seq, seq + 2u, __ATOMIC_RELEASE);

    eczas_hal_set_bias(0);
    fs_evt_done = 0;
    drops_reported = __atomic_load_n(&overflow_frames, __ATOMIC_RELAXED);
    __atomic_fetch_add(&s_timebase_epoch, 1u, __ATOMIC_ACQ_REL);
}

uint32_t eczas_hal_timebase_epoch(void)
{
    return __atomic_load_n(&s_timebase_epoch, __ATOMIC_ACQUIRE);
}

int eczas_hal_request_adc_pause(int pause, uint32_t timeout_ms)
{
    int target = pause ? 1 : 0;
    TaskHandle_t task;
    uint32_t waited = 0u;

    __atomic_store_n(&s_adc_pause_req, target, __ATOMIC_RELEASE);
    task = __atomic_load_n(&dsp_task_h, __ATOMIC_ACQUIRE);
    if (task)
        xTaskNotifyGive(task);

    while (__atomic_load_n(&s_adc_pause_ack, __ATOMIC_ACQUIRE) != target) {
        if (waited >= timeout_ms)
            return -1;
        vTaskDelay(pdMS_TO_TICKS(5));
        waited += 5u;
    }
    return 0;
}

int eczas_hal_dsp_service_pause(int *resumed_out)
{
    int req = __atomic_load_n(&s_adc_pause_req, __ATOMIC_ACQUIRE);
    int ack = __atomic_load_n(&s_adc_pause_ack, __ATOMIC_RELAXED);

    if (resumed_out)
        *resumed_out = 0;

    if (req && !ack) {
        /* Keep the regression and bias: demod events already queued for
         * app_task still map through the pre-pause timebase while paused.
         * Only the unread ring is dropped; the full reset happens on resume. */
        eczas_hal_stop_adc();
        __atomic_store_n(&q_r, __atomic_load_n(&q_w, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
        __atomic_store_n(&s_adc_pause_ack, 1, __ATOMIC_RELEASE);
        return 1;
    }
    if (!req && ack) {
        hal_reset_timebase();
        (void)eczas_hal_start_adc();
        __atomic_store_n(&s_adc_pause_ack, 0, __ATOMIC_RELEASE);
        if (resumed_out)
            *resumed_out = 1;
        return 0;
    }
    return ack;
}

int eczas_hal_take_frame(int16_t *dst, int cap, int *n_out, int64_t *hw_end)
{
    uint32_t r;
    uint32_t w;
    int n;

    if (!dst || !n_out || !hw_end || cap <= 0)
        return 0;
    r = __atomic_load_n(&q_r, __ATOMIC_RELAXED);
    w = __atomic_load_n(&q_w, __ATOMIC_ACQUIRE);
    if (r == w)
        return 0;
    n = slots[r].n;
    if (n > cap)
        n = cap;
    if (n < 0)
        n = 0;
    if (n > 0)
        memcpy(dst, slots[r].s, (size_t)n * sizeof(int16_t));
    *hw_end = eczas_u64_join(slots[r].hw_lo, slots[r].hw_hi);
    *n_out = n;
    __atomic_store_n(&q_r, (r + 1u) % ADC_SLOTS, __ATOMIC_RELEASE);
    return 1;
}

void eczas_hal_set_bias(int64_t bias)
{
    uint32_t seq = __atomic_load_n(&bias_pub.seq, __ATOMIC_RELAXED);
    uint64_t u = (uint64_t)bias;

    __atomic_store_n(&bias_pub.seq, seq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    bias_pub.lo = (uint32_t)u;
    bias_pub.hi = (uint32_t)(u >> 32);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&bias_pub.seq, seq + 2u, __ATOMIC_RELEASE);
}

static int64_t bias_snapshot(void)
{
    int i;

    for (i = 0; i < 16; i++) {
        uint32_t s1 = __atomic_load_n(&bias_pub.seq, __ATOMIC_ACQUIRE);
        uint32_t lo;
        uint32_t hi;

        if (s1 & 1u)
            continue;
        lo = bias_pub.lo;
        hi = bias_pub.hi;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s1 == __atomic_load_n(&bias_pub.seq, __ATOMIC_ACQUIRE))
            return eczas_u64_join(lo, hi);
    }
    return eczas_u64_join(bias_pub.lo, bias_pub.hi);
}

static void reg_snapshot(eczas_hal_reg_t *out)
{
    int i;

    eczas_hal_reg_init(out);
    for (i = 0; i < 16; i++) {
        uint32_t s1 = __atomic_load_n(&reg.seq, __ATOMIC_ACQUIRE);

        if (s1 & 1u)
            continue;
        *out = reg.r;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s1 == __atomic_load_n(&reg.seq, __ATOMIC_ACQUIRE))
            break;
    }
}

static int64_t hal_sample_to_local_us(void *ctx, int64_t sample_q16)
{
    eczas_hal_reg_t r;

    (void)ctx;
    reg_snapshot(&r);
    return eczas_hal_reg_sample_to_us(&r, sample_q16, bias_snapshot());
}

/* SPSC drops after the fs line: one EVT per DROPS_EVT_MIN_US at most,
 * carrying the count since the previous report. */
static void maybe_drops_evt(void)
{
    uint32_t drops = __atomic_load_n(&overflow_frames, __ATOMIC_RELAXED);
    int64_t now;
    char text[48];

    if (drops == drops_reported)
        return;
    now = eczas_hal_read_us();
    if (now - drops_evt_us < DROPS_EVT_MIN_US)
        return;
    snprintf(text, sizeof text, "adc drops %lu",
             (unsigned long)(drops - drops_reported));
    if (eczas_hal_log_evt(text) == 0) {
        drops_reported = drops;
        drops_evt_us = now;
    }
}

void eczas_hal_maybe_fs_evt(void)
{
    eczas_hal_reg_t r;
    int64_t dn;
    int64_t dt;
    int64_t tenths;
    uint32_t drops;
    char text[96];
    long long whole;
    long long frac;

    if (fs_evt_done) {
        maybe_drops_evt();
        return;
    }
    reg_snapshot(&r);
    dn = r.n1 - r.n0;
    dt = r.t1 - r.t0;
    if (r.ready < 2 || dt < FS_EVT_SPAN_US || dn <= 0)
        return;
    if (dn > INT64_MAX / 10000000LL)
        tenths = (dn / dt) * 10000000LL;
    else
        tenths = (dn * 10000000LL) / dt;
    whole = (long long)(tenths / 10);
    frac = (long long)(tenths % 10);
    drops = __atomic_load_n(&overflow_frames, __ATOMIC_RELAXED);
    if (drops == 0u)
        snprintf(text, sizeof text, "adc fs %lld.%lld Hz", whole, frac);
    else
        snprintf(text, sizeof text, "adc fs %lld.%lld Hz drops %lu",
                 whole, frac, (unsigned long)drops);
    if (eczas_hal_log_evt(text) == 0) {
        fs_evt_done = 1;
        drops_reported = drops;
        drops_evt_us = eczas_hal_read_us();
        ESP_LOGI(TAG, "%s", text);
    }
}

void eczas_hal_adc_housekeeping(void)
{
    static int raw_logged;
    static int no_conv_evt;
    static int empty_evt;
    static int idle_polls;
    uint32_t seen;
    uint32_t queued;
    uint32_t empty;

    if (__atomic_load_n(&s_adc_pause_ack, __ATOMIC_ACQUIRE))
        return;

    if (!raw_logged && __atomic_load_n(&raw_seen, __ATOMIC_ACQUIRE) != 0u) {
        ESP_LOGI(TAG, "adc raw 0x%04lx 0x%04lx",
                 (unsigned long)raw0, (unsigned long)raw1);
        raw_logged = 1;
    }

    seen = __atomic_load_n(&frames_seen, __ATOMIC_RELAXED);
    queued = __atomic_load_n(&queued_frames, __ATOMIC_RELAXED);
    empty = __atomic_load_n(&empty_frames, __ATOMIC_RELAXED);
    if (seen == 0u) {
        idle_polls++;
        if (idle_polls >= 4 && !no_conv_evt) {
            eczas_hal_log_evt("adc no conversions");
            no_conv_evt = 1;
        }
        return;
    }
    if (!empty_evt && queued == 0u && empty >= 8u && seen > (uint32_t)ADC_WARMUP_FRAMES + 8u) {
        char text[80];

        snprintf(text, sizeof text, "adc no ch%d samples raw 0x%04lx 0x%04lx",
                 (int)ADC_CHAN, (unsigned long)raw0, (unsigned long)raw1);
        if (eczas_hal_log_evt(text) == 0)
            empty_evt = 1;
    }
}

void eczas_hal_fill(eczas_hal_t *hal)
{
    memset(hal, 0, sizeof *hal);
    hal->now_us = hal_now_us;
    hal->sample_to_local_us = hal_sample_to_local_us;
    hal->pps_schedule = hal_pps_schedule;
    hal->led_set = hal_led_set;
    hal->uart_nmea_write = hal_nmea_write;
    hal->uart_diag_write = hal_diag_write;
}
