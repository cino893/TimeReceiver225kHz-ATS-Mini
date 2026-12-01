#ifndef ECZAS_ATS_MINI_FONT_H
#define ECZAS_ATS_MINI_FONT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Crisp 5x10 embedded UTF-8 bitmap font stored entirely in Flash .rodata
 * (0 bytes SRAM). Rows 0..1 hold Polish top accents, rows 2..8 hold the 7px
 * glyph body, and row 9 holds descenders and Polish ogonki. */
#define ATS_FONT_W    5
#define ATS_FONT_H    10
#define ATS_FONT_ADV  6

typedef struct {
    uint8_t rows[ATS_FONT_H]; /* Bit 4 = leftmost pixel (x=0), Bit 0 = rightmost (x=4) */
} ats_glyph_t;

/* Decode next UTF-8 codepoint from *p and advance *p.
 * Returns 0 at NUL terminator, '?' on malformed UTF-8 sequences. */
uint32_t ats_utf8_next(const char **p);

/* Lookup glyph bitmap for Unicode codepoint (ASCII 0x20..0x7E, all 18 Polish
 * diacritic letters, degree '°', micro 'µ', arrow '→', bullet '•'). */
const ats_glyph_t *ats_font_lookup(uint32_t codepoint);

/* Measure pixel width of a UTF-8 string at integer scale >= 1. */
int ats_font_measure_px(const char *utf8, int scale);

#ifdef __cplusplus
}
#endif

#endif /* ECZAS_ATS_MINI_FONT_H */
