#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include "core/font.h"

constexpr int kWidth = 480;
constexpr int kHeight = 800;
constexpr size_t kFrameBytes = kWidth * kHeight / 8;

enum class Align { Left, Center, Right };

// Portrait drawing onto a buffer laid out the way the panel wants it
// (800 x 480 landscape, 1 = white). The caller owns the buffer.
class Canvas {
public:
    explicit Canvas(uint8_t* buffer) : buf_(buffer) {}
    void clear(bool black = false);
    void set(int x, int y, bool black);
    bool get(int x, int y) const;  // true = black
    void fill(int x, int y, int w, int h, bool black = true);
    void frame(int x, int y, int w, int h, int thickness);
    void line(int x0, int y0, int x1, int y1, int thickness, bool black = true);
    // y is the vertical middle of the line of text. Returns the width drawn.
    int text(int x, int y, const std::string& s, const Font& f, Align a = Align::Left, bool black = true);
    const uint8_t* data() const { return buf_; }

private:
    uint8_t* buf_;
};
