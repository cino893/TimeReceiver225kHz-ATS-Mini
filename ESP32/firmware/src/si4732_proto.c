#include "si4732_proto.h"

#include <string.h>

size_t si4732_build_power_up_am(uint8_t out[3])
{
    /* ARG1: XOSCEN (0x10) | FUNC=AM/SW/LW Receive (0x01) = 0x11
     * ARG2: OPMODE=Analog Out (0x05) */
    out[0] = SI4732_CMD_POWER_UP;
    out[1] = 0x11u;
    out[2] = 0x05u;
    return 3u;
}

size_t si4732_build_power_up_ssb_patch(uint8_t out[3])
{
    /* ARG1: PATCH (0x20) | XOSCEN (0x10) | FUNC=AM/SW/LW Receive (0x01) = 0x31
     * ARG2: OPMODE=Analog Out (0x05) */
    out[0] = SI4732_CMD_POWER_UP;
    out[1] = 0x31u;
    out[2] = 0x05u;
    return 3u;
}

size_t si4732_build_power_down(uint8_t out[1])
{
    out[0] = SI4732_CMD_POWER_DOWN;
    return 1u;
}

size_t si4732_build_get_rev(uint8_t out[1])
{
    out[0] = SI4732_CMD_GET_REV;
    return 1u;
}

size_t si4732_build_get_int_status(uint8_t out[1])
{
    out[0] = SI4732_CMD_GET_INT_STATUS;
    return 1u;
}

size_t si4732_build_set_property(uint8_t out[6], uint16_t prop, uint16_t val)
{
    out[0] = SI4732_CMD_SET_PROPERTY;
    out[1] = 0x00u;
    out[2] = (uint8_t)((prop >> 8) & 0xFFu);
    out[3] = (uint8_t)(prop & 0xFFu);
    out[4] = (uint8_t)((val >> 8) & 0xFFu);
    out[5] = (uint8_t)(val & 0xFFu);
    return 6u;
}

size_t si4732_build_am_deemphasis(uint8_t out[6], uint16_t mode)
{
    return si4732_build_set_property(out, SI4732_PROP_AM_DEEMPHASIS, mode);
}

size_t si4732_build_am_avc_max_gain(uint8_t out[6], uint16_t gain)
{
    return si4732_build_set_property(out, SI4732_PROP_AM_AVC_MAX_GAIN, gain);
}

size_t si4732_build_am_tune_freq(uint8_t out[6], uint16_t freq_khz)
{
    if (freq_khz < SI4732_LW_MIN_KHZ) {
        freq_khz = SI4732_LW_MIN_KHZ;
    } else if (freq_khz > SI4732_LW_MAX_KHZ) {
        freq_khz = SI4732_LW_MAX_KHZ;
    }
    out[0] = SI4732_CMD_AM_TUNE_FREQ;
    out[1] = 0x00u; /* standard AM tune */
    out[2] = (uint8_t)((freq_khz >> 8) & 0xFFu);
    out[3] = (uint8_t)(freq_khz & 0xFFu);
    out[4] = 0x00u; /* ANTCAP high = auto */
    out[5] = 0x00u; /* ANTCAP low  = auto */
    return 6u;
}

size_t si4732_build_ssb_tune_freq(uint8_t out[6], uint16_t freq_khz, bool upper_sideband)
{
    if (freq_khz < SI4732_LW_MIN_KHZ) {
        freq_khz = SI4732_LW_MIN_KHZ;
    } else if (freq_khz > SI4732_LW_MAX_KHZ) {
        freq_khz = SI4732_LW_MAX_KHZ;
    }
    /* AN332 SSB patch: ARG1 bit7=USBLSB (1=USB, 0=LSB -> 0x80 USB, 0x40 LSB) */
    out[0] = SI4732_CMD_AM_TUNE_FREQ;
    out[1] = upper_sideband ? 0x80u : 0x40u;
    out[2] = (uint8_t)((freq_khz >> 8) & 0xFFu);
    out[3] = (uint8_t)(freq_khz & 0xFFu);
    out[4] = 0x00u;
    out[5] = 0x00u;
    return 6u;
}

size_t si4732_build_ssb_bfo(uint8_t out[6], int16_t bfo_hz)
{
    if (bfo_hz < SI4732_BFO_MIN_HZ) {
        bfo_hz = SI4732_BFO_MIN_HZ;
    } else if (bfo_hz > SI4732_BFO_MAX_HZ) {
        bfo_hz = SI4732_BFO_MAX_HZ;
    }
    return si4732_build_set_property(out, SI4732_PROP_SSB_BFO, (uint16_t)bfo_hz);
}

size_t si4732_build_ssb_mode(uint8_t out[6], uint8_t bw_idx, bool avc_en, bool cutoff_en)
{
    /* Verified AN332 / pu2clr SSB_MODE (0x0101) bit layout:
     *   bits 3:0  = AUDIOBW     (0=1.2k, 1=2.2k, 2=3.0k, 3=4.0k, 4=500Hz, 5=1.0k)
     *   bits 7:4  = SBCUTFLT    (1 << 4 = low-pass cutoff enabled, 0 = disabled)
     *   bits 11:8 = AVC_DIVIDER (0)
     *   bit  12   = AVCEN       (1 << 12 = AVC enabled)
     *   bit  13   = SMUTESEL    (0 = RSSI)
     *   bit  15   = DSP_AFCDIS  (1 << 15 = 1 = SSB mode, AFC OFF)
     * Default (bw=1, avc_en=true, cutoff_en=true)  => 0x9011
     *         (bw=1, avc_en=false, cutoff_en=true) => 0x8011 */
    uint16_t val = (uint16_t)(bw_idx & SI4732_SSB_MODE_AUDIOBW_MASK);
    if (cutoff_en) {
        val |= (uint16_t)(1u << SI4732_SSB_MODE_SBCUTFLT_SH);
    }
    if (avc_en) {
        val |= (uint16_t)SI4732_SSB_MODE_AVCEN;
    }
    val |= (uint16_t)SI4732_SSB_MODE_DSP_AFCDIS;
    return si4732_build_set_property(out, SI4732_PROP_SSB_MODE, val);
}

size_t si4732_build_volume(uint8_t out[6], uint8_t vol_0_63)
{
    if (vol_0_63 > SI4732_VOL_MAX) {
        vol_0_63 = SI4732_VOL_MAX;
    }
    return si4732_build_set_property(out, SI4732_PROP_RX_VOLUME, (uint16_t)vol_0_63);
}

size_t si4732_build_hard_mute(uint8_t out[6], bool mute_left, bool mute_right)
{
    uint16_t val = 0u;
    if (mute_right) {
        val |= 0x01u;
    }
    if (mute_left) {
        val |= 0x02u;
    }
    return si4732_build_set_property(out, SI4732_PROP_RX_HARD_MUTE, val);
}

size_t si4732_build_am_rsq_status(uint8_t out[2], bool clear_int)
{
    out[0] = SI4732_CMD_AM_RSQ_STATUS;
    out[1] = clear_int ? 0x01u : 0x00u;
    return 2u;
}

bool si4732_status_has_stc(uint8_t status)
{
    return ((status & SI4732_STATUS_CTS) != 0u) &&
           ((status & SI4732_STATUS_ERR) == 0u) &&
           ((status & SI4732_STATUS_STCINT) != 0u);
}

bool si4732_parse_rev(const uint8_t resp[9], si4732_rev_t *out)
{
    if (resp == NULL || out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->status = resp[0];
    if ((resp[0] & SI4732_STATUS_CTS) == 0u || (resp[0] & SI4732_STATUS_ERR) != 0u) {
        return false;
    }
    out->part_number = resp[1];
    out->fw_major = resp[2];
    out->fw_minor = resp[3];
    out->patch_id = (uint16_t)(((uint16_t)resp[4] << 8) | resp[5]);
    out->cmp_major = resp[6];
    out->cmp_minor = resp[7];
    out->chip_rev = resp[8];
    return true;
}

bool si4732_parse_rsq(const uint8_t resp[8], si4732_rsq_t *out)
{
    if (resp == NULL || out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->status = resp[0];
    if ((resp[0] & SI4732_STATUS_CTS) == 0u || (resp[0] & SI4732_STATUS_ERR) != 0u) {
        return false;
    }
    out->valid = (resp[2] & 0x01u) != 0u;
    out->soft_mute = (resp[2] & 0x08u) != 0u;
    out->rssi_dbuv = resp[4];
    out->snr_db = resp[5];
    return true;
}

uint32_t si4732_crc32(const uint8_t *data, size_t len)
{
    if (data == NULL) {
        return 0u;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0u; i < len; ++i) {
        crc ^= (uint32_t)data[i];
        for (int b = 0; b < 8; ++b) {
            if ((crc & 1u) != 0u) {
                crc = (crc >> 1) ^ 0xEDB88320u;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

bool si4732_patch_validate(const uint8_t *data, size_t len, uint32_t expected_crc32, bool check_crc)
{
    if (data == NULL || len < SI4732_PATCH_CHUNK_BYTES || len > SI4732_MAX_PATCH_BYTES) {
        return false;
    }
    if ((len % SI4732_PATCH_CHUNK_BYTES) != 0u) {
        return false;
    }
    /* Every Si473x patch consists of 8-byte commands starting with 0x15 (PATCH_ARGS) or 0x16 (PATCH_DATA) */
    for (size_t off = 0u; off < len; off += SI4732_PATCH_CHUNK_BYTES) {
        uint8_t op = data[off];
        if (op != SI4732_CMD_PATCH_ARGS && op != SI4732_CMD_PATCH_DATA) {
            return false;
        }
    }
    if (check_crc && si4732_crc32(data, len) != expected_crc32) {
        return false;
    }
    return true;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return (int)(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (int)(c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (int)(c - 'A');
    }
    return -1;
}

int si4732_hex_decode(const char *hex, uint8_t *out, size_t out_cap)
{
    if (hex == NULL || out == NULL) {
        return -1;
    }
    size_t count = 0u;
    int hi = -1;
    for (const char *p = hex; *p != '\0'; ++p) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ':' || c == ',') {
            continue;
        }
        int nib = hex_nibble(c);
        if (nib < 0) {
            return -1;
        }
        if (hi < 0) {
            hi = nib;
        } else {
            if (count >= out_cap) {
                return -1;
            }
            out[count++] = (uint8_t)((hi << 4) | nib);
            hi = -1;
        }
    }
    if (hi >= 0) {
        return -1; /* odd number of hex digits */
    }
    return (int)count;
}
