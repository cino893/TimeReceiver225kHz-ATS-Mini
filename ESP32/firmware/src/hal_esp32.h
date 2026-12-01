#ifndef ECZAS_HAL_ESP32_H
#define ECZAS_HAL_ESP32_H

#include "am_radio_dsp.h"
#include "eczas_app/hal.h"

#include <stddef.h>
#include <stdint.h>

/* DMA frame handed to eczas_demod_process. 400 samples at 40 kHz is 10 ms. */
#define ECZAS_ADC_FRAME 400

/* GPTimer, GPIO, UART, LO, audio PWM. 0 when the microsecond clock is running.
 * ADC, LO and UART failures are reported and do not fail bringup. */
int eczas_hal_bringup(void);

void eczas_hal_fill(eczas_hal_t *hal);

/* Free-running local microseconds. Same clock as hal->now_us. */
int64_t eczas_hal_read_us(void);

/* Task handles are void* so this header does not include FreeRTOS. */
void eczas_hal_bind_app_task(void *task);
void eczas_hal_bind_dsp_task(void *task);

/* Called on the dsp task, before the receive loop. Installs the ADC and
 * starts conversions. The sample ring itself is static. */
int eczas_hal_start_adc(void);

/* Stop and release continuous ADC DMA (used on ATS-Mini V4 before Wi-Fi starts
 * because ESP32-S3 cannot run ADC2 concurrently with Wi-Fi). */
void eczas_hal_stop_adc(void);

/* Copy one parsed frame out of the ring. 1 if a frame was taken. */
int eczas_hal_take_frame(int16_t *dst, int cap, int *n, int64_t *hw_end);

/* Hardware index = demod index + bias. The dsp task writes it and the
 * app task reads it inside sample_to_local_us, so the int64 is published
 * as two 32-bit words. */
void eczas_hal_set_bias(int64_t bias_samples);

/* One EVT after the regression span reaches 2 s, then "adc drops <delta>"
 * at most every 10 s while the sample ring keeps dropping. dsp task only. */
void eczas_hal_maybe_fs_evt(void);

/* One-shot log of the first DMA words, and one EVT if ADC1 channel 0 never appears. */
void eczas_hal_adc_housekeeping(void);

void eczas_hal_diag_flush(void);

/* One EVT line into the diag ring. Task context on either core.
 * Does not write the UART; app_task flushes the ring. */
int eczas_hal_log_evt(const char *text);

/* Write one pre-formatted NUL-terminated line (including '\n') into the diag ring. */
int eczas_hal_diag_write_line(const char *line);

/* Switch LO LEDC frequency between NARROWBAND (225.989 kHz, 0xB100) and
 * WIDEBAND_RADIO (215.054 kHz, 0xBA00). Returns 0 if divider verified. */
int eczas_hal_set_rx_mode(eczas_rx_mode_t mode);

/* Current LO frequency in rounded Hz (225989 or 215054). */
uint32_t eczas_hal_get_lo_hz(void);

/* Drive 8-bit 312.5 kHz LEDC PWM audio output on PIN_AUDIO_OUT (D2 / GPIO3).
 * When enabled == 0, holds midpoint silence (duty 128) to avoid DC pop on C32. */
void eczas_hal_audio_pwm_set(int enabled, int16_t pcm_sample);

/* Non-blocking USB-Serial/JTAG ASCII line reader. Returns 1 when a complete
 * newline-terminated command is written into buf (NUL-terminated), else 0. */
int eczas_hal_usb_read_cmd(char *buf, size_t cap);

int eczas_hal_nmea_pending(void);
void eczas_hal_nmea_send(void);

#endif
