#ifndef GFX_FONT_H
#define GFX_FONT_H
#include <stdint.h>

typedef struct {
    int16_t x0, y0;
    uint8_t w, h;
    uint16_t adv64;
    uint32_t off;
} Glyph;

typedef struct {
    int px;
    int ascent, descent;
    const Glyph *glyphs;
} Font;

extern const unsigned char font_blob[];
extern const Font font_ui12, font_ui13, font_ui14, font_ui16;
extern const Font font_semi13, font_semi14, font_semi16, font_semi20, font_bold28, font_light48;

#endif
