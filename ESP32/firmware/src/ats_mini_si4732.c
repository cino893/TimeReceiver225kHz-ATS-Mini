#include "ats_mini_si4732.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "ats_si4732";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static bool s_ok;
static bool s_ssb_active;
static bool s_powered_up;
static ats_radio_mode_t s_applied_mode = ATS_MODE_COUNT;
static uint16_t s_applied_freq;

static void delay_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static bool si4732_wait_cts(uint32_t timeout_ms)
{
    uint32_t elapsed = 0u;
    while (elapsed <= timeout_ms) {
        uint8_t status = 0u;
        if (i2c_master_receive(s_dev, &status, 1u, 50) == ESP_OK) {
            if ((status & SI4732_STATUS_CTS) != 0u) {
                return (status & SI4732_STATUS_ERR) == 0u;
            }
        }
        delay_ms(2u);
        elapsed += 2u;
    }
    return false;
}

static bool si4732_wait_cts_fast(uint32_t timeout_ms)
{
    uint32_t max_us = timeout_ms * 1000u;
    uint32_t elapsed_us = 0u;
    while (elapsed_us <= max_us) {
        uint8_t status = 0u;
        if (i2c_master_receive(s_dev, &status, 1u, 50) == ESP_OK) {
            if ((status & SI4732_STATUS_CTS) != 0u) {
                return (status & SI4732_STATUS_ERR) == 0u;
            }
        }
        esp_rom_delay_us(200u);
        elapsed_us += 200u;
    }
    return false;
}

static bool si4732_send_cmd_fast(const uint8_t *cmd, size_t len, uint32_t cts_ms)
{
    if (!s_dev || !cmd || len == 0u) {
        return false;
    }
    if (i2c_master_transmit(s_dev, cmd, len, 100) != ESP_OK) {
        return false;
    }
    return si4732_wait_cts_fast(cts_ms);
}

static bool si4732_send_cmd(const uint8_t *cmd, size_t len, uint32_t cts_ms)
{
    if (!s_dev || !cmd || len == 0u) {
        return false;
    }
    if (i2c_master_transmit(s_dev, cmd, len, 100) != ESP_OK) {
        return false;
    }
    return si4732_wait_cts(cts_ms);
}

static bool si4732_send_cmd_read(const uint8_t *cmd, size_t len, uint8_t *resp, size_t rlen)
{
    if (!si4732_send_cmd(cmd, len, 120u)) {
        return false;
    }
    if (resp && rlen > 0u) {
        if (i2c_master_receive(s_dev, resp, rlen, 100) != ESP_OK) {
            return false;
        }
    }
    return true;
}

static bool si4732_wait_stc(uint32_t timeout_ms)
{
    uint8_t cmd[1];
    size_t n = si4732_build_get_int_status(cmd);
    uint32_t elapsed = 0u;
    while (elapsed <= timeout_ms) {
        uint8_t status = 0u;
        if (si4732_send_cmd_read(cmd, n, &status, 1u) &&
            si4732_status_has_stc(status)) {
            return true;
        }
        delay_ms(5u);
        elapsed += 5u;
    }
    return false;
}

static void si4732_hw_reset(void)
{
    gpio_set_level((gpio_num_t)ATS_PIN_AUDIO_MUTE, 1);
    gpio_set_level((gpio_num_t)ATS_PIN_SI4732_RST, 0);
    delay_ms(15u);
    gpio_set_level((gpio_num_t)ATS_PIN_SI4732_RST, 1);
    delay_ms(15u);
    s_powered_up = false;
    s_ssb_active = false;
}

static bool si4732_boot_am(void)
{
    uint8_t cmd[6];
    si4732_hw_reset();
    size_t n = si4732_build_power_up_am(cmd);
    if (!si4732_send_cmd(cmd, n, 250u)) {
        return false;
    }
    delay_ms(25u);
    /* Wide 6 kHz AM filter, EU 50 us de-emphasis, high LW AVC gain, soft mute off */
    n = si4732_build_set_property(cmd, SI4732_PROP_AM_CHANNEL_FILTER, 0x0000u);
    (void)si4732_send_cmd(cmd, n, 80u);
    n = si4732_build_am_deemphasis(cmd, SI4732_AM_DEEMPHASIS_50US);
    (void)si4732_send_cmd(cmd, n, 80u);
    n = si4732_build_am_avc_max_gain(cmd, SI4732_AM_AVC_MAX_GAIN_LW);
    (void)si4732_send_cmd(cmd, n, 80u);
    n = si4732_build_set_property(cmd, SI4732_PROP_AM_SOFT_MUTE_MAX, 0x0000u);
    (void)si4732_send_cmd(cmd, n, 80u);
    s_powered_up = true;
    s_ssb_active = false;
    return true;
}

static bool si4732_boot_ssb(const uint8_t *patch_buf, size_t patch_len)
{
    uint8_t cmd[6];
    if (!si4732_patch_validate(patch_buf, patch_len, 0u, false)) {
        return false;
    }
    si4732_hw_reset();
    size_t n = si4732_build_power_up_ssb_patch(cmd);
    if (!si4732_send_cmd(cmd, n, 250u)) {
        return false;
    }
    delay_ms(20u);

    /* Download user-supplied 8-byte patch frames into SI4732 RAM at 400 kHz I2C
     * with fast 200 us CTS polling (yielding every 16 chunks to feed WDT). */
    size_t chunk_idx = 0u;
    for (size_t off = 0u; off < patch_len; off += SI4732_PATCH_CHUNK_BYTES) {
        if (!si4732_send_cmd_fast(patch_buf + off, SI4732_PATCH_CHUNK_BYTES, 120u)) {
            ESP_LOGE(TAG, "SSB patch chunk failed at offset %u", (unsigned)off);
            return false;
        }
        chunk_idx++;
        if ((chunk_idx & 0x0Fu) == 0u) {
            vTaskDelay(1);
        }
    }
    delay_ms(20u);
    /* Disable AFC and enable 2.2 kHz audio BW for phase-stable 225 kHz e-CzasPL */
    n = si4732_build_ssb_mode(cmd, 1u, true, true);
    (void)si4732_send_cmd(cmd, n, 100u);
    n = si4732_build_am_avc_max_gain(cmd, SI4732_AM_AVC_MAX_GAIN_LW);
    (void)si4732_send_cmd(cmd, n, 80u);
    n = si4732_build_set_property(cmd, SI4732_PROP_AM_SOFT_MUTE_MAX, 0x0000u);
    (void)si4732_send_cmd(cmd, n, 80u);
    s_powered_up = true;
    s_ssb_active = true;
    ESP_LOGI(TAG, "SI4732 booted with user SSB patch (%u bytes)", (unsigned)patch_len);
    return true;
}

int ats_si4732_init(void)
{
    const gpio_num_t out_pins[4] = {
        (gpio_num_t)ATS_PIN_POWER_ON,
        (gpio_num_t)ATS_PIN_SI4732_RST,
        (gpio_num_t)ATS_PIN_AUDIO_MUTE,
        (gpio_num_t)ATS_PIN_AMP_EN,
    };
    for (int i = 0; i < 4; ++i) {
        gpio_config_t io;
        memset(&io, 0, sizeof(io));
        io.pin_bit_mask = 1ULL << (unsigned)out_pins[i];
        io.mode = GPIO_MODE_OUTPUT;
        (void)gpio_config(&io);
    }

    /* Enable 3.3 V radio/LCD rail first */
    gpio_set_level((gpio_num_t)ATS_PIN_POWER_ON, 1);
    gpio_set_level((gpio_num_t)ATS_PIN_AUDIO_MUTE, 1);
    gpio_set_level((gpio_num_t)ATS_PIN_AMP_EN, 0);
    gpio_set_level((gpio_num_t)ATS_PIN_SI4732_RST, 0);
    delay_ms(30u);
    gpio_set_level((gpio_num_t)ATS_PIN_SI4732_RST, 1);
    delay_ms(20u);

    i2c_master_bus_config_t bcfg;
    memset(&bcfg, 0, sizeof(bcfg));
    bcfg.i2c_port = I2C_NUM_0;
    bcfg.sda_io_num = (gpio_num_t)ATS_PIN_I2C_SDA;
    bcfg.scl_io_num = (gpio_num_t)ATS_PIN_I2C_SCL;
    bcfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bcfg.glitch_ignore_cnt = 7u;
    bcfg.flags.enable_internal_pullup = true;

    if (i2c_new_master_bus(&bcfg, &s_bus) != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus failed");
        s_ok = false;
        return -1;
    }

    uint16_t addr = 0u;
    if (i2c_master_probe(s_bus, SI4732_I2C_ADDR_PRIMARY, 80) == ESP_OK) {
        addr = SI4732_I2C_ADDR_PRIMARY;
    } else if (i2c_master_probe(s_bus, SI4732_I2C_ADDR_ALT, 80) == ESP_OK) {
        addr = SI4732_I2C_ADDR_ALT;
    }
    if (addr == 0u) {
        ESP_LOGE(TAG, "SI4732 not found on I2C (0x11 / 0x63)");
        s_ok = false;
        return -1;
    }

    i2c_device_config_t dcfg;
    memset(&dcfg, 0, sizeof(dcfg));
    dcfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dcfg.device_address = addr;
    dcfg.scl_speed_hz = 400000u; /* SI4732 supports 400 kHz Fast-mode I2C */
    if (i2c_master_bus_add_device(s_bus, &dcfg, &s_dev) != ESP_OK) {
        ESP_LOGE(TAG, "i2c_master_bus_add_device failed");
        s_ok = false;
        return -1;
    }

    bool booted = false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (si4732_boot_am()) {
            booted = true;
            break;
        }
        ESP_LOGW(TAG, "SI4732 AM boot retry %d/3", attempt + 1);
        delay_ms(20u);
    }
    if (!booted) {
        ESP_LOGE(TAG, "SI4732 AM power-up failed after 3 attempts");
        s_ok = false;
        return -1;
    }

    uint8_t cmd[1] = {0};
    uint8_t resp[9];
    si4732_rev_t rev;
    size_t rev_len = si4732_build_get_rev(cmd);
    if (si4732_send_cmd_read(cmd, rev_len, resp, sizeof(resp)) &&
        si4732_parse_rev(resp, &rev)) {
        ESP_LOGI(TAG, "SI4732-A10 detected @0x%02x part=%u rev=%c fw=%c.%c",
                 (unsigned)addr, (unsigned)rev.part_number,
                 rev.chip_rev ? (char)rev.chip_rev : '?',
                 rev.fw_major ? (char)rev.fw_major : '?',
                 rev.fw_minor ? (char)rev.fw_minor : '?');
    }
    s_ok = true;
    return 0;
}

int ats_si4732_apply(const ats_ui_state_t *ui, const uint8_t *patch_buf, size_t patch_len)
{
    uint8_t cmd[6];
    if (!ui || !s_dev) {
        return -1;
    }

    bool want_ssb = (ui->mode == ATS_MODE_ECZAS_SSB) &&
                    (patch_buf != NULL && patch_len >= SI4732_PATCH_CHUNK_BYTES);
    if (!s_ok || !s_powered_up || want_ssb != s_ssb_active) {
        bool ok = false;
        for (int attempt = 0; attempt < 3; ++attempt) {
            ok = want_ssb ? si4732_boot_ssb(patch_buf, patch_len) : si4732_boot_am();
            if (ok) {
                break;
            }
            ESP_LOGW(TAG, "SI4732 %s boot retry %d/3", want_ssb ? "SSB" : "AM", attempt + 1);
            delay_ms(20u);
        }
        if (!ok && want_ssb) {
            ok = si4732_boot_am();
        }
        if (!ok) {
            s_ok = false;
            return -1;
        }
        s_ok = true;
        s_applied_mode = ATS_MODE_COUNT;
        s_applied_freq = 0u;
    }

    /* H4: NEVER tune AM mode to 224 kHz! Without SSB patch, fall back to 225 kHz AM. */
    uint16_t freq;
    if (s_ssb_active) {
        freq = SI4732_ECZAS_SSB_KHZ;
    } else if (ui->mode == ATS_MODE_ECZAS_SSB) {
        freq = SI4732_ECZAS_AM_KHZ;
    } else {
        freq = ats_ui_effective_freq_khz(ui);
    }

    if (s_applied_mode != ui->mode || s_applied_freq != freq) {
        bool tuned = false;
        for (int attempt = 0; attempt < 3; ++attempt) {
            size_t n = s_ssb_active ? si4732_build_ssb_tune_freq(cmd, freq, true)
                                    : si4732_build_am_tune_freq(cmd, freq);
            if (si4732_send_cmd(cmd, n, 250u)) {
                tuned = true;
                break;
            }
            ESP_LOGW(TAG, "SI4732 tune %u kHz retry %d/3", (unsigned)freq, attempt + 1);
            delay_ms(15u);
        }
        if (!tuned) {
            s_ok = false;
            return -1;
        }
        if (!si4732_wait_stc(150u)) {
            ESP_LOGW(TAG, "SI4732 STC timeout after tuning to %u kHz (%s)",
                     (unsigned)freq, s_ssb_active ? "SSB" : "AM");
        }
        s_applied_mode = ui->mode;
        s_applied_freq = freq;
    }

    if (s_ssb_active) {
        size_t n = si4732_build_ssb_bfo(cmd, ui->bfo_hz);
        (void)si4732_send_cmd(cmd, n, 80u);
    }

    /* H2: Pin RX_VOLUME to calibrated level (58/63) in active e-CzasPL SSB mode
     * so turning down listening volume cannot starve LOUT -> IO11 ADC. */
    uint8_t rx_vol = (ui->mode == ATS_MODE_ECZAS_SSB && s_ssb_active)
                         ? SI4732_ECZAS_FIXED_VOL
                         : ui->volume;
    size_t vn = si4732_build_volume(cmd, rx_vol);
    (void)si4732_send_cmd(cmd, vn, 80u);
    size_t mn = si4732_build_hard_mute(cmd, false, false);
    (void)si4732_send_cmd(cmd, mn, 80u);

    /* Unmute SI4732 analog LOUT/jack so IO11 receives audio; toggle speaker amp via IO10 */
    gpio_set_level((gpio_num_t)ATS_PIN_AUDIO_MUTE, 0);
    gpio_set_level((gpio_num_t)ATS_PIN_AMP_EN, ui->speaker_on ? 1 : 0);
    return 0;
}

bool ats_si4732_poll_rsq(si4732_rsq_t *out)
{
    uint8_t cmd[2];
    uint8_t resp[8];
    if (!s_ok || !out) {
        return false;
    }
    size_t n = si4732_build_am_rsq_status(cmd, false);
    if (!si4732_send_cmd_read(cmd, n, resp, sizeof(resp))) {
        return false;
    }
    return si4732_parse_rsq(resp, out);
}

bool ats_si4732_is_ok(void)
{
    return s_ok;
}

bool ats_si4732_is_ssb_active(void)
{
    return s_ssb_active;
}
