#ifndef ECZAS_HAL_ESP32_H
#define ECZAS_HAL_ESP32_H

#include "am_radio_dsp.h"
#include "eczas_app/hal.h"

#include <stddef.h>
#include <stdint.h>

/* ADC cadence handed to eczas_demod_process (10 ms per frame on both boards):
 *   - ATS-Mini V4: 8 kS/s RTC oneshot timer -> 80 samples / 10 ms frame
 *   - XIAO ESP32-S3: 40 kS/s ADC1 DMA       -> 400 samples / 10 ms frame */
#ifdef BOARD_ATS_MINI_V4
#define ECZAS_ADC_FS_HZ 8000
#define ECZAS_ADC_FRAME 80
#else
#define ECZAS_ADC_FS_HZ 40000
#define ECZAS_ADC_FRAME 400
#endif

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

/* Stop ADC acquisition (dsp task only; other tasks must use
 * eczas_hal_request_adc_pause so dsp_task remains the single owner of ADC
 * start/stop and q_r). */
void eczas_hal_stop_adc(void);

/* Thread-safe pause/resume request from any task (e.g. app_task before Wi-Fi
 * start/stop on ATS-Mini V4). Wakes dsp_task and waits up to timeout_ms for
 * dsp_task to complete the stop/start and reset the sample timebase.
 * Returns 0 on acknowledgement, -1 on timeout. */
int eczas_hal_request_adc_pause(int pause, uint32_t timeout_ms);

/* Called by dsp_task inside its loop to service pause/resume requests cleanly.
 * Returns 1 while ADC is paused, 0 when running. Sets *resumed_out = 1 on the
 * single call that transitions paused -> running so dsp_task can reset demod
 * continuity and local sample counters. */
int eczas_hal_dsp_service_pause(int *resumed_out);

/* Sample-index timebase generation. Incremented by dsp_task each time an ADC
 * resume restarts the hardware sample counter and regression. Demod events
 * carrying sample indices from an older epoch must be dropped, because they
 * can no longer be mapped to local time. */
uint32_t eczas_hal_timebase_epoch(void);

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

/* Write one pre-formatted NUL-terminated line (including '\n') into the diag ring.
 * Lines go to the TinyUSB CDC port in Monitor mode; in the NMEA modes only
 * app_task replies inside eczas_hal_diag_reply_begin/end() are kept, and in
 * Radio (UAC1, no CDC) everything is dropped. */
int eczas_hal_diag_write_line(const char *line);
void eczas_hal_diag_reply_begin(void);
void eczas_hal_diag_reply_end(void);

/* Switch LO LEDC frequency between NARROWBAND (225.989 kHz, 0xB100) and
 * WIDEBAND_RADIO (215.054 kHz, 0xBA00). Returns 0 if divider verified. */
int eczas_hal_set_rx_mode(eczas_rx_mode_t mode);

/* Current LO frequency in rounded Hz (225989 or 215054). */
uint32_t eczas_hal_get_lo_hz(void);

/* Drive 8-bit 312.5 kHz LEDC PWM audio output on PIN_AUDIO_OUT (D2 / GPIO3).
 * When enabled == 0, holds midpoint silence (duty 128) to avoid DC pop on C32. */
void eczas_hal_audio_pwm_set(int enabled, int16_t pcm_sample);

/* Non-blocking TinyUSB CDC-ACM ASCII line reader. Returns 1 when a complete
 * newline-terminated command is written into buf (NUL-terminated), else 0. */
int eczas_hal_usb_read_cmd(char *buf, size_t cap);

int eczas_hal_nmea_pending(void);
void eczas_hal_nmea_send(void);

#endif
