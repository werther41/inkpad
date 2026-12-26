#pragma once
#include <memory>
#include <string>
#include <vector>
#include "core/canvas.h"

// A note, laid out in pages. Made in the background, because a long note takes a while.
struct DocLine {
    enum Mark : uint8_t { None, Bullet, Open, Done, Rule };
    int16_t x, y;       // y is the middle of the line
    const Font* font;
    std::string text;
    Mark mark = None;   // drawn to the left of the text
    bool quote = false; // a bar at the left
    int16_t step = 0;   // line height
};
struct Document {
    int64_t id = 0;
    int size = 0;       // text size it was laid out for
    std::string title, folder;
    std::vector<std::vector<DocLine>> pages;  // never empty
};
constexpr int kTextSizes = 4;
extern const Font* const kBodyFonts[kTextSizes];
std::shared_ptr<const Document> layoutNote(int64_t id, const std::string& path, const std::string& changed, const std::string& markdown, int size);
void drawPage(Canvas& c, const std::vector<DocLine>& page);
void checkbox(Canvas& c, int x, int y, int side, bool done, bool black = true);  // y is the middle
