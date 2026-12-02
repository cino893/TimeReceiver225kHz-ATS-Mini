#ifndef ECZAS_USB_MODE_PROTO_H
#define ECZAS_USB_MODE_PROTO_H

/* Pure-C (host-testable) core of the four TinyUSB Plug-and-Play USB modes:
 * mode enum + NVS-safe validation, USB descriptor metadata (VID/PID/product),
 * USB-Serial command parsing, CDC line-state bootloader triggers, NMEA $GPZDA
 * derivation, and the UAC1 audio helpers (2x upsampler, 988.7 Hz notch,
 * lock-free SPSC PCM ring). No ESP-IDF / TinyUSB / FreeRTOS headers here. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    USB_MODE_MONITOR = 0,    /* CDC-ACM: CLI + telemetry (Web Monitor) — fresh-flash default */
    USB_MODE_TIME_NMEA = 1,  /* CDC-ACM: pure NMEA 0183 ($GPZDA + $GPRMC @ 1 Hz) */
    USB_MODE_RADIO_UAC = 2,  /* UAC1 microphone 16 kHz / 16-bit / mono */
    USB_MODE_RADIO_TIME = 3, /* Composite (IAD): UAC1 + CDC-ACM NMEA */
    USB_MODE_COUNT = 4
} eczas_usb_mode_t;

#define USB_MODE_DEFAULT        USB_MODE_MONITOR

/* Espressif VID with four distinct PIDs: Windows caches the driver binding per
 * (VID, PID, bcdDevice), so every interface layout gets its own PID. */
#define ECZAS_USB_VID           0x303Au
#define ECZAS_USB_PID_MONITOR   0x4001u
#define ECZAS_USB_PID_TIME      0x4002u
#define ECZAS_USB_PID_RADIO     0x4003u
#define ECZAS_USB_PID_RADIO_TIME 0x4004u
#define ECZAS_USB_BCD_DEVICE    0x0220u /* v2.2.0: also keeps clear of TinyUSB examples (0x0100) */
#define ECZAS_USB_MANUFACTURER  "cino893 e-CzasPL"

/* UAC1 stream: 16 kHz, 16-bit signed PCM, mono. Nominal 32 B per 1 ms frame;
 * wMaxPacketSize 34 B leaves room for the +1 sample async flow control. */
#define ECZAS_UAC_RATE_HZ       16000u
#define ECZAS_UAC_BYTES_PER_MS  32u
#define ECZAS_UAC_EP_SIZE       34u
#define ECZAS_AUDIO_IN_RATE_HZ  8000u

/* e-CzasPL 225 kHz carrier after the SI4732 224 kHz USB demod (BFO -11 Hz). */
#define ECZAS_NOTCH_HZ          988.7f
#define ECZAS_NOTCH_Q           4.0f

typedef struct {
    eczas_usb_mode_t mode;
    const char *token;       /* "monitor" | "time" | "radio" | "radio_time" (telemetry / JSON) */
    const char *cmd_name;    /* "MONITOR" | "TIME" | "RADIO" | "RADIO_TIME" (USB MODE ...) */
    const char *label_pl;    /* LCD label (Polish, fits 320x170) */
    const char *product;     /* ASCII iProduct string */
    const char *profile;     /* "CDC-ACM" | "CDC-ACM-NMEA" | "UAC1" | "UAC1+CDC-IAD" (no spaces) */
    uint16_t pid;
    bool has_cdc;
    bool has_uac;
    bool cdc_is_nmea;        /* CDC carries only NMEA (+ explicit command replies) */
} eczas_usb_mode_info_t;

bool usb_mode_is_valid(int mode);
/* Any out-of-range stored value (corrupt / future NVS) falls back to Monitor. */
eczas_usb_mode_t usb_mode_sanitize(int mode);
const eczas_usb_mode_info_t *usb_mode_info(eczas_usb_mode_t mode);
const char *usb_mode_token(eczas_usb_mode_t mode);
const char *usb_mode_label_pl(eczas_usb_mode_t mode);
uint16_t usb_mode_pid(eczas_usb_mode_t mode);
eczas_usb_mode_t usb_mode_next(eczas_usb_mode_t mode, int delta);

/* Mode the SSB patch upload should switch to: Monitor -> Czas (NMEA), any
 * other mode stays as the user chose it. */
eczas_usb_mode_t usb_mode_after_patch(eczas_usb_mode_t current, bool patch_ok);

typedef enum {
    USB_CMD_NONE = 0,
    USB_CMD_SET_MODE = 1,    /* USB MODE MONITOR|TIME|RADIO|RADIO_TIME (or 0..3) */
    USB_CMD_STATUS = 2,      /* USB STATUS / USB MODE */
    USB_CMD_BOOTLOADER = 3,  /* BOOTLOADER / USB BOOT */
    USB_CMD_BAD_MODE = 4     /* USB MODE <unknown> */
} usb_cmd_kind_t;

usb_cmd_kind_t usb_mode_parse_cmd(const char *line, eczas_usb_mode_t *mode_out);

/* "USB mode=monitor pid=0x4001 profile=CDC-ACM product=..." (no '\n'). */
size_t usb_mode_format_status(char *out, size_t cap, eczas_usb_mode_t mode);

/* CDC-ACM line-state bootloader triggers (Arduino-compatible):
 *  - 1200-baud touch: DTR falls while the line coding is 1200 baud;
 *  - esptool/esptool-js classic reset: (DTR=0,RTS=1) then (DTR=1,RTS=0)
 *    within 1 s (only when esptool_reset is enabled, i.e. Monitor mode). */
typedef enum {
    USB_LINE_ACT_NONE = 0,
    USB_LINE_ACT_BOOTLOADER = 1
} usb_line_action_t;

#define USB_LINE_TOUCH_BAUD     1200u
#define USB_LINE_ESPTOOL_WIN_MS 1000u

typedef struct {
    bool dtr;
    bool rts;
    bool esptool_reset;
    bool armed;
    uint32_t baud;
    uint32_t arm_ms;
} usb_line_tracker_t;

void usb_line_init(usb_line_tracker_t *t, bool esptool_reset);
usb_line_action_t usb_line_on_coding(usb_line_tracker_t *t, uint32_t baud, uint32_t now_ms);
usb_line_action_t usb_line_on_state(usb_line_tracker_t *t, bool dtr, bool rts, uint32_t now_ms);

/* Build "$GPZDA,hhmmss.00,dd,mm,yyyy,00,00*CS\r\n" from a "$GPRMC,..." line.
 * Returns the length, or 0 when the RMC carries no valid ('A') time. */
size_t usb_nmea_zda_from_rmc(const char *rmc, size_t rmc_len, char *out, size_t cap);

/* 2x linear-interpolation upsampler: one 8 kHz sample -> two 16 kHz samples. */
typedef struct {
    int16_t prev;
} usb_up2_t;

void usb_up2_init(usb_up2_t *st);
void usb_up2_process(usb_up2_t *st, int16_t in, int16_t out[2]);

/* RBJ biquad notch (direct form I, float). */
typedef struct {
    float b0, b1, b2, a1, a2;
    float x1, x2, y1, y2;
} usb_notch_t;

void usb_notch_init(usb_notch_t *st, float fs_hz, float f0_hz, float q);
void usb_notch_reset(usb_notch_t *st);
int16_t usb_notch_process(usb_notch_t *st, int16_t in);

/* Lock-free single-producer / single-consumer int16 PCM ring (zero heap).
 * Producer: dsp task. Consumer: TinyUSB UAC TX callback. */
#define USB_PCM_RING_LEN 2048u
_Static_assert((USB_PCM_RING_LEN & (USB_PCM_RING_LEN - 1u)) == 0u, "ring length must be 2^n");

typedef struct {
    int16_t buf[USB_PCM_RING_LEN];
    uint32_t head;           /* producer-owned */
    uint32_t tail;           /* consumer-owned */
    uint32_t dropped;        /* producer-owned overflow counter */
} usb_pcm_ring_t;

void usb_pcm_ring_init(usb_pcm_ring_t *r);
uint32_t usb_pcm_ring_count(const usb_pcm_ring_t *r);
/* Push both upsampled samples or none. Returns false (and counts) when full. */
bool usb_pcm_ring_push2(usb_pcm_ring_t *r, const int16_t s[2]);
/* Pop up to max samples. Returns the number copied. */
uint32_t usb_pcm_ring_pop(usb_pcm_ring_t *r, int16_t *dst, uint32_t max);
/* Consumer-side discard of everything queued. */
void usb_pcm_ring_flush(usb_pcm_ring_t *r);

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_USB_MODE_PROTO_H */
