#ifndef ECZAS_USB_DEVICE_H
#define ECZAS_USB_DEVICE_H

/* ESP32-S3 USB-OTG (TinyUSB) device for the four Plug-and-Play USB modes.
 * Pure-C policy (PIDs, parsing, DSP helpers) lives in usb_mode_proto.{h,c}. */

#include "usb_mode_proto.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    USB_DEV_REBOOT_NONE = 0,
    USB_DEV_REBOOT_MODE = 1,       /* persisted a new mode -> esp_restart() */
    USB_DEV_REBOOT_BOOTLOADER = 2  /* ROM USB download mode (USB-Serial/JTAG 303A:1001) */
} usb_dev_reboot_t;

/* NVS namespace "eczas_usb", key "usb_mode" (u8). Initialises NVS if needed.
 * Missing or corrupt values -> USB_MODE_MONITOR. */
eczas_usb_mode_t usb_dev_load_mode(void);
int usb_dev_save_mode(eczas_usb_mode_t mode);

/* Take the internal PHY for USB-OTG and start TinyUSB with the descriptor set
 * of `mode` (call once from app_main). Routes ESP_LOG to the CDC port in
 * Monitor mode only. */
int usb_dev_start(eczas_usb_mode_t mode);

eczas_usb_mode_t usb_dev_mode(void);
const eczas_usb_mode_info_t *usb_dev_info(void);
bool usb_dev_mounted(void);

/* CDC-ACM (Monitor / Czas / Radio+Czas). All calls are non-blocking. */
size_t usb_dev_cdc_read(uint8_t *buf, size_t cap);
size_t usb_dev_cdc_write(const uint8_t *buf, size_t n);
void usb_dev_cdc_flush(void);
/* One NMEA burst per second: stale unsent bytes are discarded first so a
 * host that was not reading never receives an old timestamp. */
void usb_dev_cdc_write_nmea(const uint8_t *buf, size_t n);

/* UAC1: true while the host has the 16 kHz stream open (alt setting 1). */
bool usb_dev_uac_streaming(void);
/* dsp task only: one 8 kHz sample -> 2x upsampler -> lock-free ring. */
void usb_dev_uac_push_8k(int16_t pcm);
uint32_t usb_dev_uac_dropped(void);

/* Persist `mode` now and reboot after delay_ms so replies / LCD notices reach
 * the user before the USB device disappears and re-enumerates. */
int usb_dev_request_mode(eczas_usb_mode_t mode, uint32_t delay_ms);
void usb_dev_request_bootloader(uint32_t delay_ms);
usb_dev_reboot_t usb_dev_pending_reboot(void);
/* Mode a pending USB_DEV_REBOOT_MODE will boot into. */
eczas_usb_mode_t usb_dev_pending_mode(void);

#endif /* ECZAS_USB_DEVICE_H */
