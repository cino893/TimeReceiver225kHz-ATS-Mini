#ifndef ECZAS_ATS_MINI_SI4732_H
#define ECZAS_ATS_MINI_SI4732_H

#include "ats_mini_ui.h"
#include "si4732_proto.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Verified ATS-Mini V4 radio GPIOs (esp32-si4732/ats-mini Common.h) */
#define ATS_PIN_POWER_ON    15
#define ATS_PIN_SI4732_RST  16
#define ATS_PIN_I2C_SCL     17
#define ATS_PIN_I2C_SDA     18
#define ATS_PIN_AUDIO_MUTE  3
#define ATS_PIN_AMP_EN      10

int ats_si4732_init(void);
int ats_si4732_apply(const ats_ui_state_t *ui, const uint8_t *patch_buf, size_t patch_len);
bool ats_si4732_poll_rsq(si4732_rsq_t *out);
bool ats_si4732_is_ok(void);
bool ats_si4732_is_ssb_active(void);

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_ATS_MINI_SI4732_H */
