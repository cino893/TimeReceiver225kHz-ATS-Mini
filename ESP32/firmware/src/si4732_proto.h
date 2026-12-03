#ifndef ECZAS_SI4732_PROTO_H
#define ECZAS_SI4732_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Verified SI4732-A10 7-bit I2C addresses (SEN=LOW -> 0x11, SEN=HIGH -> 0x63) */
#define SI4732_I2C_ADDR_PRIMARY  0x11u
#define SI4732_I2C_ADDR_ALT      0x63u

/* Standard SI4732 command opcodes (AN332) */
#define SI4732_CMD_POWER_UP      0x01u
#define SI4732_CMD_GET_REV       0x10u
#define SI4732_CMD_POWER_DOWN    0x11u
#define SI4732_CMD_SET_PROPERTY  0x12u
#define SI4732_CMD_GET_PROPERTY  0x13u
#define SI4732_CMD_GET_INT_STAT  0x14u
#define SI4732_CMD_GET_INT_STATUS 0x14u
#define SI4732_CMD_PATCH_ARGS    0x15u
#define SI4732_CMD_PATCH_DATA    0x16u
#define SI4732_CMD_AM_TUNE_FREQ  0x40u
#define SI4732_CMD_AM_RSQ_STATUS 0x43u

/* Status byte bits */
#define SI4732_STATUS_CTS        0x80u
#define SI4732_STATUS_ERR        0x40u
#define SI4732_STATUS_STCINT     0x01u

/* Key SI4732 properties */
#define SI4732_PROP_SSB_BFO           0x0100u
#define SI4732_PROP_SSB_MODE          0x0101u
#define SI4732_PROP_AM_DEEMPHASIS     0x3100u
#define SI4732_PROP_AM_CHANNEL_FILTER 0x3102u
#define SI4732_PROP_AM_AVC_MAX_GAIN   0x3103u
#define SI4732_PROP_AM_SOFT_MUTE_MAX  0x3302u
#define SI4732_PROP_RX_VOLUME         0x4000u
#define SI4732_PROP_RX_HARD_MUTE      0x4001u

/* EU / 225 kHz Longwave tuning defaults (AN332) */
#define SI4732_AM_DEEMPHASIS_50US     0x0001u /* 50 us de-emphasis (Europe) */
#define SI4732_AM_AVC_MAX_GAIN_LW     0x7800u /* High clean AVC gain for weak 225 kHz LW */

/* AN332 / pu2clr SSB_MODE (0x0101) explicit bitfield masks & shifts */
#define SI4732_SSB_MODE_AUDIOBW_MASK  0x000Fu /* bits 3:0  AUDIOBW (1 = 2.2 kHz) */
#define SI4732_SSB_MODE_SBCUTFLT_SH   4u      /* bits 7:4  SBCUTFLT (1 = cutoff filter ON) */
#define SI4732_SSB_MODE_AVC_DIV_SH    8u      /* bits 11:8 AVC_DIVIDER (0 = default) */
#define SI4732_SSB_MODE_AVCEN         (1u << 12) /* bit 12  AVCEN (1 = AVC enabled) */
#define SI4732_SSB_MODE_SMUTESEL      (1u << 13) /* bit 13  SMUTESEL (0 = RSSI) */
#define SI4732_SSB_MODE_DSP_AFCDIS    (1u << 15) /* bit 15  DSP_AFCDIS (1 = SSB, AFC OFF) */

/* Frequency & parameter limits */
#define SI4732_LW_MIN_KHZ        150u
#define SI4732_LW_MAX_KHZ        30000u
#define SI4732_ECZAS_AM_KHZ      225u
#define SI4732_ECZAS_SSB_KHZ     224u
#define SI4732_ECZAS_BFO_DEFAULT (-11) /* 1000 + (-11) = 989 Hz ≈ 988.70 Hz beat at 224 kHz USB */
#define SI4732_ECZAS_FIXED_VOL   58u   /* Calibrated LOUT level driving IO11 ADC in PCSK-225 mode */
#define SI4732_BFO_MIN_HZ        (-16000)
#define SI4732_BFO_MAX_HZ        (16000)
#define SI4732_VOL_MAX           63u

/* Optional user-supplied SSB patch bounds (NEVER bundled in repository) */
#define SI4732_PATCH_CHUNK_BYTES 8u
#define SI4732_MAX_PATCH_BYTES   16384u

typedef struct {
    uint8_t status;
    uint8_t part_number;
    uint8_t fw_major;
    uint8_t fw_minor;
    uint16_t patch_id;
    uint8_t cmp_major;
    uint8_t cmp_minor;
    uint8_t chip_rev;
} si4732_rev_t;

typedef struct {
    uint8_t status;
    bool valid;
    bool soft_mute;
    uint8_t rssi_dbuv;
    uint8_t snr_db;
} si4732_rsq_t;

/* Command builders (return number of bytes written to out[]) */
size_t si4732_build_power_up_am(uint8_t out[3]);
size_t si4732_build_power_up_ssb_patch(uint8_t out[3]);
size_t si4732_build_power_down(uint8_t out[1]);
size_t si4732_build_get_rev(uint8_t out[1]);
size_t si4732_build_get_int_status(uint8_t out[1]);
size_t si4732_build_set_property(uint8_t out[6], uint16_t prop, uint16_t val);
size_t si4732_build_am_deemphasis(uint8_t out[6], uint16_t mode);
size_t si4732_build_am_avc_max_gain(uint8_t out[6], uint16_t gain);
size_t si4732_build_am_tune_freq(uint8_t out[6], uint16_t freq_khz);
size_t si4732_build_ssb_tune_freq(uint8_t out[6], uint16_t freq_khz, bool upper_sideband);
size_t si4732_build_ssb_bfo(uint8_t out[6], int16_t bfo_hz);
size_t si4732_build_ssb_mode(uint8_t out[6], uint8_t bw_idx, bool avc_en, bool cutoff_en);
size_t si4732_build_volume(uint8_t out[6], uint8_t vol_0_63);
size_t si4732_build_hard_mute(uint8_t out[6], bool mute_left, bool mute_right);
size_t si4732_build_am_rsq_status(uint8_t out[2], bool clear_int);

/* Response parsers */
bool si4732_status_has_stc(uint8_t status);
bool si4732_parse_rev(const uint8_t resp[9], si4732_rev_t *out);
bool si4732_parse_rsq(const uint8_t resp[8], si4732_rsq_t *out);

/* Optional user-supplied SSB patch helpers (CRC32 + structural validation + hex decoder) */
uint32_t si4732_crc32(const uint8_t *data, size_t len);
bool si4732_patch_validate(const uint8_t *data, size_t len, uint32_t expected_crc32, bool check_crc);
int si4732_hex_decode(const char *hex, uint8_t *out, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_SI4732_PROTO_H */
