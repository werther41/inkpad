#pragma once
#include <cstdint>

struct Glyph {
    uint32_t offset;
    uint16_t code;
    uint8_t w, h;
    int8_t x, y;  // top-left, relative to the pen position on the baseline
    uint8_t advance;
};

struct Font {
    const uint8_t* bits;
    const Glyph* glyphs;  // sorted by code
    uint16_t count;
    int16_t ascent, descent;
    const Glyph* find(uint32_t code) const;
};

namespace fonts {
extern const Font r22, r24, r26, r30, r34, r38, r44, b24, b26, b30, b34, b42, b64;
}
