#ifndef ECZAS_ATS_MINI_BOARD_H
#define ECZAS_ATS_MINI_BOARD_H

#include "ats_mini_ui.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Verified ATS-Mini V4 encoder & battery GPIOs */
#define ATS_PIN_ENC_B     1
#define ATS_PIN_ENC_A     2
#define ATS_PIN_ENC_SW    21
#define ATS_PIN_VBAT_MON  4  /* ADC1_CH3 */

typedef struct {
    bool has_wifi_req;
    bool wifi_on;
    bool has_dnr_req;
    bool dnr_on;
} ats_board_ctrl_req_t;

/* Reads the persisted USB mode from usb_device.c (call after usb_dev_start). */
int ats_mini_board_start(void);
/* Encoder button (IO21) pressed at power-on -> USB mode falls back to Monitor. */
bool ats_mini_boot_button_held(void);
/* Lock-free copy of the SI4732 radio mode for the dsp task (UAC1 notch). */
ats_radio_mode_t ats_mini_get_radio_mode(void);
void ats_mini_update_adc_rms(uint8_t rms_pct);
void ats_mini_set_wifi_paused(bool paused);
/* xx:57 time-listen window state for the LCD (Wi-Fi paused, ADC2/IO11 listening). */
void ats_mini_set_sync_state(bool window_active, uint16_t rem_s, bool auto_on);
void ats_mini_update_time(int64_t posix_us, bool has_fix, bool frame_sync, float cnr_db, float f_if_hz);
bool ats_mini_poll_ctrl_req(ats_board_ctrl_req_t *out);
void ats_mini_sync_system_state(ats_wifi_state_t wifi_state,
                                const char *ip,
                                const char *ssid,
                                bool ntp_active,
                                uint32_t ntp_requests,
                                bool wifi_on,
                                bool dnr_on,
                                bool usb_audio_on);
int ats_mini_handle_cmd(const char *raw_line);
void ats_mini_emit_telemetry(void);

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_ATS_MINI_BOARD_H */
