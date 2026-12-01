#ifndef ECZAS_ATS_MINI_LCD_H
#define ECZAS_ATS_MINI_LCD_H

#include "ats_mini_ui.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Verified ATS-Mini V4 320x170 8-bit parallel i80 LCD GPIOs */
#define ATS_LCD_PIN_RST  5
#define ATS_LCD_PIN_CS   6
#define ATS_LCD_PIN_DC   7
#define ATS_LCD_PIN_WR   8
#define ATS_LCD_PIN_RD   9
#define ATS_LCD_PIN_BL   38

#define ATS_LCD_STRIP_H  17 /* 10 strips x 17 px = 170 px (10.8 KB DMA buffer) */

typedef enum {
    ATS_PANEL_ST7789 = 0,
    ATS_PANEL_ST7789_HG = 1,
    ATS_PANEL_GC9307 = 2
} ats_lcd_panel_t;

int ats_lcd_init(void);
void ats_lcd_set_backlight(uint8_t pct);
void ats_lcd_set_rotation(bool rotate_180);
void ats_lcd_draw_frame(const ats_ui_state_t *ui, const ats_ui_telemetry_t *tel);
const char *ats_lcd_panel_name(void);

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_ATS_MINI_LCD_H */
