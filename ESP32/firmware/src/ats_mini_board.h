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

int ats_mini_board_start(void);
void ats_mini_update_adc_rms(uint8_t rms_pct);
void ats_mini_set_wifi_paused(bool paused);
void ats_mini_update_time(int64_t posix_us, bool has_fix, bool frame_sync, float cnr_db);
int ats_mini_handle_cmd(const char *raw_line);
void ats_mini_emit_telemetry(void);

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_ATS_MINI_BOARD_H */
