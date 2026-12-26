#include "core/canvas.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include "core/text.h"

// Portrait (x, y) is panel column y, row 479 - x.
void Canvas::clear(bool black) { memset(buf_, black ? 0x00 : 0xFF, kFrameBytes); }

void Canvas::set(int x, int y, bool black) {
    if (x < 0 || y < 0 || x >= kWidth || y >= kHeight) return;
    uint8_t& b = buf_[(kWidth - 1 - x) * (kHeight / 8) + (y >> 3)];
    const uint8_t mask = 0x80 >> (y & 7);
    b = black ? (b & ~mask) : (b | mask);
}

bool Canvas::get(int x, int y) const {
    return !(buf_[(kWidth - 1 - x) * (kHeight / 8) + (y >> 3)] & (0x80 >> (y & 7)));
}

void Canvas::fill(int x, int y, int w, int h, bool black) {
    for (int i = x; i < x + w; i++)
        for (int j = y; j < y + h; j++) set(i, j, black);
}

void Canvas::frame(int x, int y, int w, int h, int t) {
    fill(x, y, w, t);
    fill(x, y + h - t, w, t);
    fill(x, y, t, h);
    fill(x + w - t, y, t, h);
}

void Canvas::line(int x0, int y0, int x1, int y1, int t, bool black) {
    const int steps = std::max({std::abs(x1 - x0), std::abs(y1 - y0), 1});
    for (int i = 0; i <= steps; i++)
        fill(x0 + (x1 - x0) * i / steps - t / 2, y0 + (y1 - y0) * i / steps - t / 2, t, t, black);
}

int Canvas::text(int x, int y, const std::string& s, const Font& f, Align a, bool black) {
    const int width = textWidth(s, f);
    if (a == Align::Center) x -= width / 2;
    if (a == Align::Right) x -= width;
    const int base = y + (f.ascent - f.descent) / 2;
    for (size_t pos = 0; pos < s.size();) {
        const Glyph* g = f.find(nextChar(s, pos));
        if (!g) continue;
        const int stride = (g->w + 7) / 8;
        const uint8_t* bits = f.bits + g->offset;
        for (int r = 0; r < g->h; r++)
            for (int c = 0; c < g->w; c++)
                if (bits[r * stride + (c >> 3)] & (0x80 >> (c & 7))) set(x + g->x + c, base + g->y + r, black);
        x += g->advance;
    }
    return width;
}
