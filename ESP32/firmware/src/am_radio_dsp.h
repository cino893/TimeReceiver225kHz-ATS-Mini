#ifndef ECZAS_AM_RADIO_DSP_H
#define ECZAS_AM_RADIO_DSP_H

#include <stddef.h>
#include <stdint.h>

/* Pure-C simultaneous Polskie Radio Program I (Jedynka, AM on 225 kHz) and
 * e-CzasPL atomic clock (PM on 225 kHz) DSP front-end.
 *
 * Zero ESP-IDF or FreeRTOS dependencies so the exact same code builds and
 * runs on ESP32-S3 and on Host CTest (GCC/Clang/ASan/UBSan/cppcheck).
 */

#define AM_RADIO_FS_IN_HZ          40000.0
#define AM_RADIO_DECIM_FACTOR      5u
#define AM_RADIO_FS_AUDIO_HZ       8000u
#define AM_RADIO_PACKET_SAMPLES    160u /* 20 ms at 8 kHz */
#define AM_RADIO_BASE64_MAX        220u /* ceil(160/3)*4 = 216 + NUL */

/* Exact LEDC integer-divider LO frequencies (APB = 80 MHz, 1-bit timer):
 *   Narrowband: 80 MHz / (2 * 177) = 225988.700565 Hz -> IF = 988.700565 Hz
 *   Wideband:   80 MHz / (2 * 186) = 215053.763441 Hz -> IF = 9946.236559 Hz
 */
#define AM_RADIO_LO_NARROW_HZ      (80000000.0 / (2.0 * 177.0))
#define AM_RADIO_LO_WIDE_HZ        (80000000.0 / (2.0 * 186.0))
#define AM_RADIO_IF_NARROW_HZ      (AM_RADIO_LO_NARROW_HZ - 225000.0)
#define AM_RADIO_IF_WIDE_HZ        (225000.0 - AM_RADIO_LO_WIDE_HZ)
#define AM_RADIO_DDC_MIX_HZ        (AM_RADIO_IF_WIDE_HZ - AM_RADIO_IF_NARROW_HZ)

#define AM_RADIO_ADC_MIDPOINT      2048.0f
#define AM_RADIO_SIN_LUT_SIZE      256u

typedef enum eczas_rx_mode {
    ECZAS_RX_MODE_NARROWBAND = 0,
    ECZAS_RX_MODE_WIDEBAND_RADIO = 1
} eczas_rx_mode_t;

typedef struct am_biquad {
    float b0;
    float b1;
    float b2;
    float a1;
    float a2;
    float z1;
    float z2;
} am_biquad_t;

typedef struct am_radio_dsp {
    eczas_rx_mode_t mode;
    int dnr_enabled;
    float dc_est;
    uint32_t ddc_phase;
    uint32_t ddc_step;
    uint32_t am_phase;
    uint32_t am_step;
    am_biquad_t clk_lpf;
    am_biquad_t am_lpf_i;
    am_biquad_t am_lpf_q;
    uint32_t decim_cnt;
    float carrier_avg;
    float hpf_x1;
    float hpf_y1;
    float nb_env;
    float nb_last_clean;
    float nb_smooth;
    float sin_tab[AM_RADIO_SIN_LUT_SIZE + 1u];
} am_radio_dsp_t;

/* Command parser result for USB-Serial/JTAG ASCII control lines. */
typedef enum am_radio_cmd_kind {
    AM_CMD_NONE = 0,
    AM_CMD_MODE_TIME = 1,
    AM_CMD_MODE_RADIO = 2,
    AM_CMD_AUDIO_PIN_ON = 3,
    AM_CMD_AUDIO_PIN_OFF = 4,
    AM_CMD_AUDIO_USB_ON = 5,
    AM_CMD_AUDIO_USB_OFF = 6,
    AM_CMD_DNR_ON = 7,
    AM_CMD_DNR_OFF = 8,
    AM_CMD_STATUS = 9
} am_radio_cmd_kind_t;

void am_radio_dsp_init(am_radio_dsp_t *st, eczas_rx_mode_t mode);
void am_radio_dsp_reset(am_radio_dsp_t *st);
void am_radio_dsp_set_mode(am_radio_dsp_t *st, eczas_rx_mode_t mode);
void am_radio_dsp_set_dnr(am_radio_dsp_t *st, int enabled);

/* Process one 40 kS/s ADC sample (12-bit centered around 2048).
 * In NARROWBAND mode: passes adc_sample straight through to *time_sample_out
 * with zero DSP overhead and sets *audio_ready = 0.
 * In WIDEBAND_RADIO mode:
 *   - DDC shifts 9946.24 Hz -> 988.70 Hz + 2.0 kHz Butterworth LPF -> *time_sample_out.
 *   - Synchronous I/Q AM envelope detector decimated 5:1 -> 8 kS/s -> *audio_pcm_out
 *     with *audio_ready = 1 on every 5th sample.
 */
void am_radio_dsp_process_sample(am_radio_dsp_t *st,
                                 int16_t adc_sample,
                                 int16_t *time_sample_out,
                                 int16_t *audio_pcm_out,
                                 int *audio_ready);

/* ITU-T G.711 mu-law 16-bit PCM <-> 8-bit codec. */
uint8_t am_ulaw_encode(int16_t sample);
int16_t am_ulaw_decode(uint8_t ulaw);

/* Standard RFC 4648 Base64 encoder (NUL-terminated).
 * Returns encoded character count (excluding NUL), or 0 on insufficient buffer.
 */
size_t am_base64_encode(const uint8_t *in, size_t in_len,
                        char *out, size_t out_cap);

/* Parse one trimmed/untrimmed ASCII command line (case-insensitive). */
am_radio_cmd_kind_t am_radio_parse_cmd(const char *line);

#endif
