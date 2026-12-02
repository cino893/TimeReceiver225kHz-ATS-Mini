#ifndef ECZAS_TUSB_CONFIG_H
#define ECZAS_TUSB_CONFIG_H

/* TinyUSB configuration for the e-CzasPL 225 kHz receiver (ESP32-S3 USB-OTG,
 * internal full-speed PHY on GPIO19/20). Injected into the espressif/tinyusb
 * component's include path by src/CMakeLists.txt. One firmware serves four
 * descriptor sets (usb_device.c), so CDC and UAC1 are both compiled in. */

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CFG_TUSB_MCU
#define CFG_TUSB_MCU                 OPT_MCU_ESP32S3
#endif
#define CFG_TUSB_OS                  OPT_OS_FREERTOS
#define CFG_TUSB_OS_INC_PATH         freertos/
#define CFG_TUSB_DEBUG               0
#define CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_ALIGN           __attribute__((aligned(4)))

#define CFG_TUD_ENABLED              1
#define CFG_TUD_MAX_SPEED            OPT_MODE_FULL_SPEED
#define CFG_TUD_ENDPOINT0_SIZE       64

#define CFG_TUD_CDC                  1
#define CFG_TUD_MSC                  0
#define CFG_TUD_HID                  0
#define CFG_TUD_MIDI                 0
#define CFG_TUD_VENDOR               0
#define CFG_TUD_AUDIO                1

/* CDC-ACM: Monitor telemetry incl. the optional Web Serial AUD stream
 * (~11 kB/s) needs a few kB of TX FIFO; RX carries CLI lines and SSB patch
 * hex chunks. */
#define CFG_TUD_CDC_RX_BUFSIZE       1024
#define CFG_TUD_CDC_TX_BUFSIZE       4096
#define CFG_TUD_CDC_EP_BUFSIZE       64

/* UAC1 microphone: 16 kHz, 16-bit, mono, async ISO IN. Nominal 32 B/ms,
 * wMaxPacketSize 34 B so flow control can add one sample per frame. The
 * software FIFO holds 32 packets (~34 ms) because the 8 kHz DSP producer
 * delivers 10 ms bursts. */
#define CFG_TUD_AUDIO_ENABLE_EP_IN           1
#define CFG_TUD_AUDIO_ENABLE_EP_OUT          0
#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP     0
#define CFG_TUD_AUDIO_EP_IN_FLOW_CONTROL     1
#define CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX   1
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX    34
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ (32 * 34)
#define CFG_TUD_AUDIO_CTRL_BUF_SZ            64

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_TUSB_CONFIG_H */
