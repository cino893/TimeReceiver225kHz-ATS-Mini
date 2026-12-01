#include "ats_mini_lcd.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_attr.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "ats_lcd";

static const int LCD_DATA_PINS[8] = {39, 40, 41, 42, 45, 46, 47, 48};

static esp_lcd_i80_bus_handle_t s_i80_bus;
static esp_lcd_panel_io_handle_t s_io;
static SemaphoreHandle_t s_tx_done;
static ats_lcd_panel_t s_panel = ATS_PANEL_ST7789;
static bool s_ready;
static bool s_bl_ready;

/* Single static DMA-capable strip buffer (320 * 17 * 2 = 10,880 bytes) */
static DMA_ATTR uint16_t s_strip[ATS_LCD_W * ATS_LCD_STRIP_H];

static bool IRAM_ATTR lcd_on_color_trans_done(esp_lcd_panel_io_handle_t panel_io,
                                              esp_lcd_panel_io_event_data_t *edata,
                                              void *user_ctx)
{
    (void)panel_io;
    (void)edata;
    (void)user_ctx;
    BaseType_t hp = pdFALSE;
    if (s_tx_done != NULL) {
        (void)xSemaphoreGiveFromISR(s_tx_done, &hp);
    }
    return hp == pdTRUE;
}

static void lcd_pin_out(int pin, int level)
{
    gpio_config_t io;
    memset(&io, 0, sizeof(io));
    io.pin_bit_mask = 1ULL << (unsigned)pin;
    io.mode = GPIO_MODE_OUTPUT;
    (void)gpio_config(&io);
    gpio_set_level((gpio_num_t)pin, level);
}

static void lcd_data_dir(bool output)
{
    for (int i = 0; i < 8; ++i) {
        gpio_config_t io;
        memset(&io, 0, sizeof(io));
        io.pin_bit_mask = 1ULL << (unsigned)LCD_DATA_PINS[i];
        io.mode = output ? GPIO_MODE_OUTPUT : GPIO_MODE_INPUT;
        io.pull_up_en = output ? GPIO_PULLUP_DISABLE : GPIO_PULLUP_ENABLE;
        (void)gpio_config(&io);
    }
}

static uint32_t lcd_probe_rddid(void)
{
    lcd_pin_out(ATS_LCD_PIN_RST, 1);
    lcd_pin_out(ATS_LCD_PIN_CS, 1);
    lcd_pin_out(ATS_LCD_PIN_DC, 1);
    lcd_pin_out(ATS_LCD_PIN_WR, 1);
    lcd_pin_out(ATS_LCD_PIN_RD, 1);

    /* Hardware reset */
    gpio_set_level((gpio_num_t)ATS_LCD_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(15));
    gpio_set_level((gpio_num_t)ATS_LCD_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    /* Write RDDID (0x04) over 8-bit parallel bus */
    lcd_data_dir(true);
    gpio_set_level((gpio_num_t)ATS_LCD_PIN_CS, 0);
    gpio_set_level((gpio_num_t)ATS_LCD_PIN_DC, 0);
    for (int i = 0; i < 8; ++i) {
        gpio_set_level((gpio_num_t)LCD_DATA_PINS[i], (0x04 >> i) & 1);
    }
    gpio_set_level((gpio_num_t)ATS_LCD_PIN_WR, 0);
    esp_rom_delay_us(2);
    gpio_set_level((gpio_num_t)ATS_LCD_PIN_WR, 1);
    esp_rom_delay_us(2);

    /* Read 1 dummy byte + 3 ID bytes by pulsing RD */
    lcd_data_dir(false);
    gpio_set_level((gpio_num_t)ATS_LCD_PIN_DC, 1);
    uint8_t bytes[4] = {0, 0, 0, 0};
    for (int b = 0; b < 4; ++b) {
        gpio_set_level((gpio_num_t)ATS_LCD_PIN_RD, 0);
        esp_rom_delay_us(2);
        uint8_t val = 0u;
        for (int i = 0; i < 8; ++i) {
            if (gpio_get_level((gpio_num_t)LCD_DATA_PINS[i])) {
                val |= (uint8_t)(1u << i);
            }
        }
        bytes[b] = val;
        gpio_set_level((gpio_num_t)ATS_LCD_PIN_RD, 1);
        esp_rom_delay_us(2);
    }
    gpio_set_level((gpio_num_t)ATS_LCD_PIN_CS, 1);

    return ((uint32_t)bytes[1] << 16) | ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

static void tx_cmd(uint8_t cmd, const uint8_t *params, size_t len)
{
    (void)esp_lcd_panel_io_tx_param(s_io, cmd, params, len);
}

static void init_st7789(bool high_gamma)
{
    static const uint8_t madctl[1] = {0x60u}; /* Landscape MX|MV, RGB */
    static const uint8_t colmod[1] = {0x55u}; /* 16-bit RGB565 */
    static const uint8_t porch[5]  = {0x0Cu, 0x0Cu, 0x00u, 0x33u, 0x33u};
    static const uint8_t gctrl[1]  = {0x35u};
    static const uint8_t vcoms[1]  = {0x28u};
    static const uint8_t lcm[1]    = {0x2Cu};
    static const uint8_t vdvvrh[1] = {0x01u};
    static const uint8_t vrhs[1]   = {0x13u};
    static const uint8_t vdvs[1]   = {0x20u};
    static const uint8_t frctrl[1] = {0x0Fu};
    static const uint8_t pwctrl[2] = {0xA4u, 0xA1u};
    static const uint8_t pvgam[14] = {
        0xD0u, 0x04u, 0x0Du, 0x11u, 0x13u, 0x2Bu, 0x3Fu,
        0x54u, 0x4Cu, 0x18u, 0x0Du, 0x0Bu, 0x1Fu, 0x23u
    };
    static const uint8_t nvgam[14] = {
        0xD0u, 0x04u, 0x0Cu, 0x11u, 0x13u, 0x2Cu, 0x3Fu,
        0x44u, 0x51u, 0x2Fu, 0x1Fu, 0x1Fu, 0x20u, 0x23u
    };

    tx_cmd(0x11u, NULL, 0u);
    vTaskDelay(pdMS_TO_TICKS(120));
    tx_cmd(0x36u, madctl, sizeof(madctl));
    tx_cmd(0x3Au, colmod, sizeof(colmod));
    tx_cmd(0xB2u, porch, sizeof(porch));
    tx_cmd(0xB7u, gctrl, sizeof(gctrl));
    tx_cmd(0xBBu, vcoms, sizeof(vcoms));
    tx_cmd(0xC0u, lcm, sizeof(lcm));
    tx_cmd(0xC2u, vdvvrh, sizeof(vdvvrh));
    tx_cmd(0xC3u, vrhs, sizeof(vrhs));
    tx_cmd(0xC4u, vdvs, sizeof(vdvs));
    tx_cmd(0xC6u, frctrl, sizeof(frctrl));
    tx_cmd(0xD0u, pwctrl, sizeof(pwctrl));
    if (high_gamma) {
        static const uint8_t gam[1] = {0x08u};
        static const uint8_t cabc[1] = {0xB1u};
        tx_cmd(0x26u, gam, sizeof(gam));
        tx_cmd(0x55u, cabc, sizeof(cabc));
    }
    tx_cmd(0xE0u, pvgam, sizeof(pvgam));
    tx_cmd(0xE1u, nvgam, sizeof(nvgam));
    tx_cmd(0x21u, NULL, 0u); /* INVON required for ST7789 IPS */
    tx_cmd(0x29u, NULL, 0u);
}

static void init_gc9307(void)
{
    static const uint8_t madctl[1] = {0x28u}; /* Landscape MV|BGR */
    static const uint8_t colmod[1] = {0x05u}; /* 16-bit RGB565 */
    static const uint8_t v98[1] = {0x98u};
    static const uint8_t v13[1] = {0x13u};
    static const uint8_t v22[1] = {0x22u};
    static const uint8_t ve8[2] = {0x12u, 0x00u};
    static const uint8_t f0[6]  = {0x45u, 0x09u, 0x08u, 0x08u, 0x26u, 0x2Au};
    static const uint8_t f1[6]  = {0x43u, 0x70u, 0x72u, 0x36u, 0x37u, 0x6Fu};
    static const uint8_t f2[6]  = {0x45u, 0x09u, 0x08u, 0x08u, 0x26u, 0x2Au};
    static const uint8_t f3[6]  = {0x43u, 0x70u, 0x72u, 0x36u, 0x37u, 0x6Fu};

    tx_cmd(0xFEu, NULL, 0u);
    tx_cmd(0xEFu, NULL, 0u);
    tx_cmd(0x36u, madctl, sizeof(madctl));
    tx_cmd(0x3Au, colmod, sizeof(colmod));
    tx_cmd(0x86u, v98, 1u);
    tx_cmd(0x89u, v13, 1u);
    tx_cmd(0xC3u, v13, 1u);
    tx_cmd(0xC4u, v13, 1u);
    tx_cmd(0xC9u, v22, 1u);
    tx_cmd(0xE8u, ve8, sizeof(ve8));
    tx_cmd(0xF0u, f0, sizeof(f0));
    tx_cmd(0xF1u, f1, sizeof(f1));
    tx_cmd(0xF2u, f2, sizeof(f2));
    tx_cmd(0xF3u, f3, sizeof(f3));
    tx_cmd(0x20u, NULL, 0u); /* INVOFF for GC9307 */
    tx_cmd(0x11u, NULL, 0u);
    vTaskDelay(pdMS_TO_TICKS(120));
    tx_cmd(0x29u, NULL, 0u);
}

static void backlight_init(void)
{
    ledc_timer_config_t timer;
    ledc_channel_config_t ch;
    memset(&timer, 0, sizeof(timer));
    timer.speed_mode = LEDC_LOW_SPEED_MODE;
    timer.duty_resolution = LEDC_TIMER_8_BIT;
    timer.timer_num = LEDC_TIMER_2;
    /* H7: 31.25 kHz exact (80 MHz / (256 * 10)) keeps backlight PWM harmonics
     * at 218.75 kHz / 250.00 kHz (>6 kHz away from 225.000 kHz carrier). */
    timer.freq_hz = 31250u;
    timer.clk_cfg = LEDC_USE_APB_CLK;
    if (ledc_timer_config(&timer) != ESP_OK) {
        return;
    }
    memset(&ch, 0, sizeof(ch));
    ch.gpio_num = ATS_LCD_PIN_BL;
    ch.speed_mode = LEDC_LOW_SPEED_MODE;
    ch.channel = LEDC_CHANNEL_2;
    ch.timer_sel = LEDC_TIMER_2;
    ch.duty = 200u;
    if (ledc_channel_config(&ch) == ESP_OK) {
        s_bl_ready = true;
    }
}

int ats_lcd_init(void)
{
    uint32_t id = lcd_probe_rddid();
    if (id == 0x009307u) {
        s_panel = ATS_PANEL_GC9307;
    } else if (id == 0x858552u) {
        s_panel = ATS_PANEL_ST7789_HG;
    } else {
        s_panel = ATS_PANEL_ST7789;
    }
    ESP_LOGI(TAG, "LCD RDDID=0x%06lx -> %s", (unsigned long)id, ats_lcd_panel_name());

    /* Keep RD high permanently during i80 write-only DMA transfers */
    lcd_pin_out(ATS_LCD_PIN_RD, 1);

    esp_lcd_i80_bus_config_t bcfg;
    memset(&bcfg, 0, sizeof(bcfg));
    bcfg.clk_src = LCD_CLK_SRC_DEFAULT;
    bcfg.dc_gpio_num = ATS_LCD_PIN_DC;
    bcfg.wr_gpio_num = ATS_LCD_PIN_WR;
    for (int i = 0; i < 8; ++i) {
        bcfg.data_gpio_nums[i] = LCD_DATA_PINS[i];
    }
    bcfg.bus_width = 8u;
    bcfg.max_transfer_bytes = sizeof(s_strip);
    if (esp_lcd_new_i80_bus(&bcfg, &s_i80_bus) != ESP_OK) {
        ESP_LOGE(TAG, "esp_lcd_new_i80_bus failed");
        return -1;
    }

    s_tx_done = xSemaphoreCreateBinary();
    if (s_tx_done == NULL) {
        ESP_LOGE(TAG, "xSemaphoreCreateBinary failed");
        return -1;
    }

    esp_lcd_panel_io_i80_config_t icfg;
    memset(&icfg, 0, sizeof(icfg));
    icfg.cs_gpio_num = ATS_LCD_PIN_CS;
    icfg.pclk_hz = 10u * 1000u * 1000u;
    icfg.trans_queue_depth = 2u;
    icfg.on_color_trans_done = lcd_on_color_trans_done;
    icfg.dc_levels.dc_idle_level = 0u;
    icfg.dc_levels.dc_cmd_level = 0u;
    icfg.dc_levels.dc_dummy_level = 0u;
    icfg.dc_levels.dc_data_level = 1u;
    icfg.lcd_cmd_bits = 8;
    icfg.lcd_param_bits = 8;
    if (esp_lcd_new_panel_io_i80(s_i80_bus, &icfg, &s_io) != ESP_OK) {
        ESP_LOGE(TAG, "esp_lcd_new_panel_io_i80 failed");
        return -1;
    }

    if (s_panel == ATS_PANEL_GC9307) {
        init_gc9307();
    } else {
        init_st7789(s_panel == ATS_PANEL_ST7789_HG);
    }

    backlight_init();
    ats_lcd_set_backlight(80u);
    s_ready = true;
    return 0;
}

void ats_lcd_set_backlight(uint8_t pct)
{
    if (!s_bl_ready) {
        return;
    }
    if (pct < 10u) pct = 10u;
    if (pct > 100u) pct = 100u;
    uint32_t duty = ((uint32_t)pct * 255u) / 100u;
    (void)ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_2, duty);
    (void)ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_2);
}

void ats_lcd_set_rotation(bool rotate_180)
{
    if (!s_ready || s_io == NULL) {
        return;
    }
    /* Flip both MY (0x80) and MX (0x40) via ^ 0xC0 for exact 180-degree rotation.
     * ST7789 / ST7789-HG: 0° = 0x60 (MX|MV, RGB), 180° = 0xA0 (MY|MV, RGB).
     * GC9307:             0° = 0x28 (MV|BGR),     180° = 0xE8 (MY|MX|MV|BGR).
     * Vertical window offset y_off=35 is symmetric: (240 - 170) / 2 == 35. */
    uint8_t base = (s_panel == ATS_PANEL_GC9307) ? 0x28u : 0x60u;
    uint8_t madctl[1] = { rotate_180 ? (uint8_t)(base ^ 0xC0u) : base };
    tx_cmd(0x36u, madctl, sizeof(madctl));
}

void ats_lcd_draw_frame(const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel)
{
    if (!s_ready || !ui || !tel) {
        return;
    }
    /* Physical 170x320 panel rotated to 320x170 has 35-row offset on Y (symmetric for 0°/180°) */
    const uint16_t y_off = 35u;
    for (int y = 0; y < ATS_LCD_H; y += ATS_LCD_STRIP_H) {
        int h = (y + ATS_LCD_STRIP_H <= ATS_LCD_H) ? ATS_LCD_STRIP_H : (ATS_LCD_H - y);
        ats_ui_render_strip(ui, tel, y, h, s_strip, true);

        uint16_t x1 = (uint16_t)(ATS_LCD_W - 1);
        uint16_t ys = (uint16_t)(y + y_off);
        uint16_t ye = (uint16_t)(y + h - 1 + y_off);
        uint8_t caset[4] = {0u, 0u, (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFFu)};
        uint8_t raset[4] = {
            (uint8_t)(ys >> 8), (uint8_t)(ys & 0xFFu),
            (uint8_t)(ye >> 8), (uint8_t)(ye & 0xFFu)
        };
        tx_cmd(0x2Au, caset, sizeof(caset));
        tx_cmd(0x2Bu, raset, sizeof(raset));
        /* Wait for single-strip DMA completion before CPU reuses s_strip for next strip */
        (void)xSemaphoreTake(s_tx_done, 0);
        if (esp_lcd_panel_io_tx_color(s_io, 0x2Cu, s_strip, (size_t)(ATS_LCD_W * h * 2)) == ESP_OK) {
            if (xSemaphoreTake(s_tx_done, pdMS_TO_TICKS(100)) != pdTRUE) {
                ESP_LOGW(TAG, "LCD DMA strip timeout at y=%d", y);
            }
        }
    }
}

const char *ats_lcd_panel_name(void)
{
    switch (s_panel) {
        case ATS_PANEL_GC9307:    return "GC9307";
        case ATS_PANEL_ST7789_HG: return "ST7789-HG";
        default:                  return "ST7789";
    }
}
