#include "usb_device.h"
#include "hal_esp32.h"

#include "tusb.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_private/usb_phy.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/soc.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "usb";

#define USB_NVS_NS       "eczas_usb"
#define USB_NVS_KEY      "usb_mode"

#define EP_CDC_NOTIF     0x81
#define EP_CDC_OUT       0x02
#define EP_CDC_IN        0x82
#define EP_AUDIO_IN      0x83

#define UAC_FU_ID        0x02 /* Feature Unit ID in TUD_AUDIO10_MIC_ONE_CH_DESCRIPTOR */
#define UAC_VOL_MIN_DB   (-60)
#define UAC_VOL_MAX_DB   0

enum {
    STRID_LANGID = 0,
    STRID_MANUFACTURER,
    STRID_PRODUCT,
    STRID_SERIAL,
    STRID_CDC,
    STRID_AUDIO,
    STRID_COUNT
};

/* ---------------------------------------------------------------- descriptors */

#define UAC_DESC_LEN   TUD_AUDIO10_MIC_ONE_CH_DESC_LEN(1)
#define UAC_IAD_LEN    8
/* IAD grouping AC + AS for the composite mode (UAC1: class 1, subclass 1, protocol 0). */
#define UAC_IAD(_first) \
    UAC_IAD_LEN, TUSB_DESC_INTERFACE_ASSOCIATION, (_first), 2, TUSB_CLASS_AUDIO, \
    AUDIO_SUBCLASS_CONTROL, AUDIO_FUNC_PROTOCOL_CODE_UNDEF, STRID_AUDIO
#define UAC_FUNC(_itf) \
    TUD_AUDIO10_MIC_ONE_CH_DESCRIPTOR((_itf), STRID_AUDIO, 2, 16, EP_AUDIO_IN, ECZAS_UAC_EP_SIZE, \
                                      ECZAS_UAC_RATE_HZ)
#define CDC_FUNC(_itf) \
    TUD_CDC_DESCRIPTOR((_itf), STRID_CDC, EP_CDC_NOTIF, 8, EP_CDC_OUT, EP_CDC_IN, CFG_TUD_CDC_EP_BUFSIZE)

#define CFG_LEN_CDC    (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)
#define CFG_LEN_UAC    (TUD_CONFIG_DESC_LEN + UAC_DESC_LEN)
#define CFG_LEN_COMP   (TUD_CONFIG_DESC_LEN + UAC_IAD_LEN + UAC_DESC_LEN + TUD_CDC_DESC_LEN)

/* Monitor (0x4001) and Czas NMEA (0x4002): CDC-ACM, interfaces 0+1. */
static const uint8_t s_cfg_cdc[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, CFG_LEN_CDC, 0x00, 500),
    CDC_FUNC(0),
};

/* Radio (0x4003): UAC1 microphone, AC interface 0 + AS interface 1. */
static const uint8_t s_cfg_uac[] = {
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, CFG_LEN_UAC, 0x00, 500),
    UAC_FUNC(0),
};

/* Radio+Czas (0x4004): composite, IAD{UAC1 0+1} + IAD{CDC-ACM 2+3}. */
static const uint8_t s_cfg_comp[] = {
    TUD_CONFIG_DESCRIPTOR(1, 4, 0, CFG_LEN_COMP, 0x00, 500),
    UAC_IAD(0),
    UAC_FUNC(0),
    CDC_FUNC(2),
};

_Static_assert(sizeof(s_cfg_cdc) == CFG_LEN_CDC, "CDC configuration length");
_Static_assert(sizeof(s_cfg_uac) == CFG_LEN_UAC, "UAC1 configuration length");
_Static_assert(sizeof(s_cfg_comp) == CFG_LEN_COMP, "composite configuration length");
_Static_assert(ECZAS_UAC_EP_SIZE == TUD_AUDIO_EP_SIZE(false, ECZAS_UAC_RATE_HZ, 2, 1),
               "UAC1 wMaxPacketSize = (16 + 1) samples * 2 B");
_Static_assert(ECZAS_UAC_EP_SIZE == CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX, "tusb_config.h EP size");

static tusb_desc_device_t s_dev_desc;
static char s_serial[13];
static uint16_t s_str_buf[33];

/* ---------------------------------------------------------------- state */

static eczas_usb_mode_t s_mode = USB_MODE_DEFAULT;
static const eczas_usb_mode_info_t *s_info;
static usb_phy_handle_t s_phy;
static TaskHandle_t s_usb_task;
static usb_line_tracker_t s_line;
static bool s_prev_dtr;

static uint32_t s_reboot_kind;      /* usb_dev_reboot_t */
static uint32_t s_reboot_mode;
static uint32_t s_reboot_at_ms;

static usb_pcm_ring_t s_ring;
static usb_up2_t s_up;
static uint32_t s_streaming;
static uint32_t s_flush_req;
static uint32_t s_mute;
static int32_t s_gain_q15 = 32767;
static int16_t s_vol_db256;

/* ---------------------------------------------------------------- NVS */

static void nvs_ready(void)
{
    esp_err_t err = nvs_flash_init();

    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        (void)nvs_flash_erase();
        (void)nvs_flash_init();
    }
}

eczas_usb_mode_t usb_dev_load_mode(void)
{
    nvs_handle_t h;
    uint8_t v = (uint8_t)USB_MODE_DEFAULT;

    nvs_ready();
    if (nvs_open(USB_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, USB_NVS_KEY, &v) != ESP_OK)
            v = (uint8_t)USB_MODE_DEFAULT;
        nvs_close(h);
    }
    return usb_mode_sanitize((int)v);
}

int usb_dev_save_mode(eczas_usb_mode_t mode)
{
    nvs_handle_t h;
    bool ok;

    nvs_ready();
    if (nvs_open(USB_NVS_NS, NVS_READWRITE, &h) != ESP_OK)
        return -1;
    ok = nvs_set_u8(h, USB_NVS_KEY, (uint8_t)usb_mode_sanitize((int)mode)) == ESP_OK &&
         nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok ? 0 : -1;
}

/* ---------------------------------------------------------------- TinyUSB descriptor callbacks */

uint8_t const *tud_descriptor_device_cb(void)
{
    return (uint8_t const *)&s_dev_desc;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    switch (s_mode) {
    case USB_MODE_RADIO_UAC:
        return s_cfg_uac;
    case USB_MODE_RADIO_TIME:
        return s_cfg_comp;
    case USB_MODE_MONITOR:
    case USB_MODE_TIME_NMEA:
    default:
        return s_cfg_cdc;
    }
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    const char *str;
    size_t n;

    (void)langid;
    if (index == STRID_LANGID) {
        s_str_buf[1] = 0x0409;
        s_str_buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | 4u);
        return s_str_buf;
    }
    switch (index) {
    case STRID_MANUFACTURER: str = ECZAS_USB_MANUFACTURER; break;
    case STRID_PRODUCT:      str = s_info->product; break;
    case STRID_SERIAL:       str = s_serial; break;
    case STRID_CDC:          str = s_info->cdc_is_nmea ? "PCSK-225 NMEA 0183" : "PCSK-225 Monitor CLI"; break;
    case STRID_AUDIO:        str = "PCSK-225 Radio 16 kHz"; break;
    default:                 return NULL;
    }
    n = strlen(str);
    if (n > 32u)
        n = 32u;
    for (size_t i = 0u; i < n; ++i)
        s_str_buf[1u + i] = (uint8_t)str[i];
    s_str_buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2u * n + 2u));
    return s_str_buf;
}

/* ---------------------------------------------------------------- CDC */

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *p_line_coding)
{
    (void)itf;
    if (p_line_coding != NULL)
        (void)usb_line_on_coding(&s_line, p_line_coding->bit_rate, now_ms());
}

/* TinyUSB task context. 1200-baud touch (all CDC modes) and the esptool /
 * esptool-js classic reset (Monitor only) enter the ROM USB download mode. */
void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts)
{
    if (usb_line_on_state(&s_line, dtr, rts, now_ms()) == USB_LINE_ACT_BOOTLOADER)
        usb_dev_request_bootloader(20u);
    if (dtr && !s_prev_dtr && s_info->cdc_is_nmea)
        (void)tud_cdc_n_write_clear(itf);
    s_prev_dtr = dtr;
}

size_t usb_dev_cdc_read(uint8_t *buf, size_t cap)
{
    if (!s_info || !s_info->has_cdc || buf == NULL || cap == 0u || !tud_mounted())
        return 0u;
    if (tud_cdc_available() == 0u)
        return 0u;
    return (size_t)tud_cdc_read(buf, (uint32_t)cap);
}

size_t usb_dev_cdc_write(const uint8_t *buf, size_t n)
{
    if (!s_info || !s_info->has_cdc || buf == NULL || n == 0u || !tud_mounted())
        return 0u;
    return (size_t)tud_cdc_write(buf, (uint32_t)n);
}

void usb_dev_cdc_flush(void)
{
    if (s_info && s_info->has_cdc && tud_mounted())
        (void)tud_cdc_write_flush();
}

void usb_dev_cdc_write_nmea(const uint8_t *buf, size_t n)
{
    if (!s_info || !s_info->has_cdc || buf == NULL || n == 0u || !tud_mounted())
        return;
    if (tud_cdc_write_available() < CFG_TUD_CDC_TX_BUFSIZE)
        (void)tud_cdc_write_clear();
    (void)tud_cdc_write(buf, (uint32_t)n);
    (void)tud_cdc_write_flush();
}

/* ---------------------------------------------------------------- UAC1 */

bool usb_dev_uac_streaming(void)
{
    return __atomic_load_n(&s_streaming, __ATOMIC_ACQUIRE) != 0u;
}

void usb_dev_uac_push_8k(int16_t pcm)
{
    int16_t pair[2];

    if (!usb_dev_uac_streaming())
        return;
    usb_up2_process(&s_up, pcm, pair);
    (void)usb_pcm_ring_push2(&s_ring, pair);
}

uint32_t usb_dev_uac_dropped(void)
{
    return s_ring.dropped;
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    uint8_t alt = tu_u16_low(tu_le16toh(p_request->wValue));

    (void)rhport;
    if (alt != 0u) {
        __atomic_store_n(&s_flush_req, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&s_streaming, 1u, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(&s_streaming, 0u, __ATOMIC_RELEASE);
    }
    return true;
}

bool tud_audio_set_itf_close_ep_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    (void)rhport;
    (void)p_request;
    __atomic_store_n(&s_streaming, 0u, __ATOMIC_RELEASE);
    return true;
}

/* Runs in the USB-OTG interrupt (TinyUSB audio xfer_isr path, not the TinyUSB
 * task): lock-free ring -> TinyUSB EP IN FIFO, no heap, no blocking. */
bool tud_audio_tx_done_isr(uint8_t rhport, uint16_t n_bytes_sent, uint8_t func_id, uint8_t ep_in,
                           uint8_t cur_alt_setting)
{
    int16_t tmp[32];
    tu_fifo_t *ff;
    uint32_t space;
    uint32_t mute = __atomic_load_n(&s_mute, __ATOMIC_RELAXED);
    int32_t gain = __atomic_load_n(&s_gain_q15, __ATOMIC_RELAXED);

    (void)rhport;
    (void)n_bytes_sent;
    (void)ep_in;
    (void)cur_alt_setting;
    if (__atomic_exchange_n(&s_flush_req, 0u, __ATOMIC_ACQ_REL) != 0u)
        usb_pcm_ring_flush(&s_ring);
    ff = tud_audio_n_get_ep_in_ff(func_id);
    if (ff == NULL)
        return true;
    space = tu_fifo_remaining(ff) / 2u;
    while (space > 0u) {
        uint32_t want = space < 32u ? space : 32u;
        uint32_t got = usb_pcm_ring_pop(&s_ring, tmp, want);

        if (got == 0u)
            break;
        for (uint32_t i = 0u; i < got; ++i)
            tmp[i] = mute ? 0 : (int16_t)(((int32_t)tmp[i] * gain) >> 15);
        (void)tud_audio_n_write(func_id, tmp, (uint16_t)(got * 2u));
        space -= got;
    }
    return true;
}

bool tud_audio_get_req_ep_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    uint8_t sel = TU_U16_HIGH(p_request->wValue);

    if (sel == AUDIO10_EP_CTRL_SAMPLING_FREQ && p_request->bRequest == AUDIO10_CS_REQ_GET_CUR) {
        uint8_t freq[3] = {
            (uint8_t)(ECZAS_UAC_RATE_HZ & 0xFFu),
            (uint8_t)((ECZAS_UAC_RATE_HZ >> 8) & 0xFFu),
            (uint8_t)((ECZAS_UAC_RATE_HZ >> 16) & 0xFFu),
        };
        return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, freq, sizeof freq);
    }
    return false;
}

bool tud_audio_set_req_ep_cb(uint8_t rhport, tusb_control_request_t const *p_request, uint8_t *pBuff)
{
    uint8_t sel = TU_U16_HIGH(p_request->wValue);

    (void)rhport;
    if (sel == AUDIO10_EP_CTRL_SAMPLING_FREQ && p_request->bRequest == AUDIO10_CS_REQ_SET_CUR &&
        p_request->wLength == 3u)
        return (tu_unaligned_read32(pBuff) & 0x00FFFFFFu) == ECZAS_UAC_RATE_HZ;
    return false;
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
    uint8_t sel = TU_U16_HIGH(p_request->wValue);
    uint8_t entity = TU_U16_HIGH(p_request->wIndex);
    int16_t v;

    if (entity != UAC_FU_ID)
        return false;
    if (sel == AUDIO10_FU_CTRL_MUTE && p_request->bRequest == AUDIO10_CS_REQ_GET_CUR) {
        uint8_t m = __atomic_load_n(&s_mute, __ATOMIC_RELAXED) ? 1u : 0u;
        return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &m, 1u);
    }
    if (sel != AUDIO10_FU_CTRL_VOLUME)
        return false;
    switch (p_request->bRequest) {
    case AUDIO10_CS_REQ_GET_CUR: v = s_vol_db256; break;
    case AUDIO10_CS_REQ_GET_MIN: v = (int16_t)(UAC_VOL_MIN_DB * 256); break;
    case AUDIO10_CS_REQ_GET_MAX: v = (int16_t)(UAC_VOL_MAX_DB * 256); break;
    case AUDIO10_CS_REQ_GET_RES: v = 256; break;
    default: return false;
    }
    return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &v, sizeof v);
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request, uint8_t *pBuff)
{
    uint8_t sel = TU_U16_HIGH(p_request->wValue);
    uint8_t entity = TU_U16_HIGH(p_request->wIndex);

    (void)rhport;
    if (entity != UAC_FU_ID || p_request->bRequest != AUDIO10_CS_REQ_SET_CUR)
        return false;
    if (sel == AUDIO10_FU_CTRL_MUTE && p_request->wLength == 1u) {
        __atomic_store_n(&s_mute, pBuff[0] ? 1u : 0u, __ATOMIC_RELAXED);
        return true;
    }
    if (sel == AUDIO10_FU_CTRL_VOLUME && p_request->wLength == 2u) {
        int32_t db256 = (int16_t)tu_unaligned_read16(pBuff);
        float g;

        if (db256 < UAC_VOL_MIN_DB * 256)
            db256 = UAC_VOL_MIN_DB * 256;
        if (db256 > UAC_VOL_MAX_DB * 256)
            db256 = UAC_VOL_MAX_DB * 256;
        s_vol_db256 = (int16_t)db256;
        g = powf(10.0f, ((float)db256 / 256.0f) / 20.0f) * 32767.0f;
        __atomic_store_n(&s_gain_q15, (int32_t)g, __ATOMIC_RELAXED);
        return true;
    }
    return false;
}

/* ---------------------------------------------------------------- reboot */

usb_dev_reboot_t usb_dev_pending_reboot(void)
{
    return (usb_dev_reboot_t)__atomic_load_n(&s_reboot_kind, __ATOMIC_ACQUIRE);
}

eczas_usb_mode_t usb_dev_pending_mode(void)
{
    return usb_mode_sanitize((int)__atomic_load_n(&s_reboot_mode, __ATOMIC_ACQUIRE));
}

static void arm_reboot(usb_dev_reboot_t kind, uint32_t delay_ms)
{
    __atomic_store_n(&s_reboot_at_ms, now_ms() + delay_ms, __ATOMIC_RELEASE);
    __atomic_store_n(&s_reboot_kind, (uint32_t)kind, __ATOMIC_RELEASE);
    if (s_usb_task == NULL) {
        /* TinyUSB never started (PHY error): reboot right away. */
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
        if (kind == USB_DEV_REBOOT_BOOTLOADER)
            REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
        esp_restart();
    }
}

int usb_dev_request_mode(eczas_usb_mode_t mode, uint32_t delay_ms)
{
    eczas_usb_mode_t m = usb_mode_sanitize((int)mode);

    if (usb_dev_pending_reboot() == USB_DEV_REBOOT_BOOTLOADER)
        return -1;
    if (usb_dev_save_mode(m) != 0)
        return -1;
    __atomic_store_n(&s_reboot_mode, (uint32_t)m, __ATOMIC_RELEASE);
    arm_reboot(USB_DEV_REBOOT_MODE, delay_ms);
    return 0;
}

void usb_dev_request_bootloader(uint32_t delay_ms)
{
    arm_reboot(USB_DEV_REBOOT_BOOTLOADER, delay_ms);
}

static void do_reboot(usb_dev_reboot_t kind)
{
    /* Drop D+ so the host sees a clean unplug before the new PID appears. */
    (void)tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(30));
    if (kind == USB_DEV_REBOOT_BOOTLOADER) {
        /* Hand the internal PHY back to USB-Serial/JTAG (the ROM download
         * mode lives there) and force download boot on the next reset. */
#ifdef RTC_CNTL_USB_PAD_ENABLE
        CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG,
                            RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL | RTC_CNTL_USB_PAD_ENABLE);
#else
        CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG, RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL);
#endif
        REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
    }
    esp_restart();
}

static void service_reboot(void)
{
    uint32_t kind = __atomic_load_n(&s_reboot_kind, __ATOMIC_ACQUIRE);

    if (kind == (uint32_t)USB_DEV_REBOOT_NONE)
        return;
    if ((int32_t)(now_ms() - __atomic_load_n(&s_reboot_at_ms, __ATOMIC_ACQUIRE)) < 0)
        return;
    do_reboot((usb_dev_reboot_t)kind);
}

/* ---------------------------------------------------------------- ESP_LOG routing */

static int usb_log_vprintf(const char *fmt, va_list ap)
{
    char line[192];
    int n;

    if (s_mode != USB_MODE_MONITOR)
        return 0;
    n = vsnprintf(line, sizeof line, fmt, ap);
    if (n <= 0)
        return n;
    if ((size_t)n >= sizeof line) {
        line[sizeof line - 2u] = '\n';
        line[sizeof line - 1u] = '\0';
    }
    (void)eczas_hal_diag_write_line(line);
    return n;
}

/* ---------------------------------------------------------------- start */

static void usb_task(void *arg)
{
    tusb_rhport_init_t init;

    (void)arg;
    memset(&init, 0, sizeof init);
    init.role = TUSB_ROLE_DEVICE;
    init.speed = TUSB_SPEED_FULL;
    if (!tusb_init(0, &init)) {
        ESP_LOGE(TAG, "tusb_init failed");
        s_usb_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    for (;;) {
        tud_task_ext(10u, false);
        service_reboot();
    }
}

int usb_dev_start(eczas_usb_mode_t mode)
{
    usb_phy_config_t phy;
    uint8_t mac[6] = { 0 };
    esp_err_t err;

    s_mode = usb_mode_sanitize((int)mode);
    s_info = usb_mode_info(s_mode);
    usb_line_init(&s_line, s_mode == USB_MODE_MONITOR);
    usb_pcm_ring_init(&s_ring);
    usb_up2_init(&s_up);

    (void)esp_efuse_mac_get_default(mac);
    snprintf(s_serial, sizeof s_serial, "%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    memset(&s_dev_desc, 0, sizeof s_dev_desc);
    s_dev_desc.bLength = sizeof(tusb_desc_device_t);
    s_dev_desc.bDescriptorType = TUSB_DESC_DEVICE;
    s_dev_desc.bcdUSB = 0x0200;
    if (s_mode == USB_MODE_RADIO_UAC) {
        /* Single UAC1 function: class defined per interface. */
        s_dev_desc.bDeviceClass = TUSB_CLASS_UNSPECIFIED;
        s_dev_desc.bDeviceSubClass = 0;
        s_dev_desc.bDeviceProtocol = 0;
    } else {
        /* CDC (and the composite) carry IADs. */
        s_dev_desc.bDeviceClass = TUSB_CLASS_MISC;
        s_dev_desc.bDeviceSubClass = MISC_SUBCLASS_COMMON;
        s_dev_desc.bDeviceProtocol = MISC_PROTOCOL_IAD;
    }
    s_dev_desc.bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE;
    s_dev_desc.idVendor = ECZAS_USB_VID;
    s_dev_desc.idProduct = s_info->pid;
    s_dev_desc.bcdDevice = ECZAS_USB_BCD_DEVICE;
    s_dev_desc.iManufacturer = STRID_MANUFACTURER;
    s_dev_desc.iProduct = STRID_PRODUCT;
    s_dev_desc.iSerialNumber = STRID_SERIAL;
    s_dev_desc.bNumConfigurations = 1;

    (void)esp_log_set_vprintf(usb_log_vprintf);

    memset(&phy, 0, sizeof phy);
    phy.controller = USB_PHY_CTRL_OTG;
    phy.target = USB_PHY_TARGET_INT;
    phy.otg_mode = USB_OTG_MODE_DEVICE;
    err = usb_new_phy(&phy, &s_phy);
    if (err != ESP_OK)
        return -1;
    if (xTaskCreatePinnedToCore(usb_task, "usb", 4096, NULL, 17, &s_usb_task, 0) != pdPASS) {
        s_usb_task = NULL;
        return -1;
    }
    return 0;
}

eczas_usb_mode_t usb_dev_mode(void)
{
    return s_mode;
}

const eczas_usb_mode_info_t *usb_dev_info(void)
{
    return usb_mode_info(s_mode);
}

bool usb_dev_mounted(void)
{
    return s_usb_task != NULL && tud_mounted();
}
