#pragma once
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "books/block.h"
#include "core/canvas.h"

// A note or a part of a book, laid out in pages. Made in the background, because a long one takes a while.
struct DocLine {
    enum Mark : uint8_t { None, Bullet, Open, Done, Rule };
    int16_t x, y;       // y is the middle of the line
    const Font* font;
    uint32_t start;     // in Document::text
    uint16_t length;
    int16_t step;       // line height
    Mark mark = None;   // drawn to the left of the text
    bool quote = false; // a bar at the left
};
struct Document {
    int64_t id = 0;
    int size = 0;       // text size it was laid out for
    std::string title, folder;
    // All lines, one after the other. A word is at nearly the same place in it for every text size.
    std::string text;
    std::vector<DocLine> lines;
    std::vector<uint32_t> pages;  // first line of each page; never empty
    int count() const { return static_cast<int>(pages.size()); }
    uint32_t start(int page) const;  // place in the text where a page starts
    uint32_t end(int page) const;
    int pageAt(uint32_t offset) const;
    std::string_view line(const DocLine& l) const { return std::string_view(text).substr(l.start, l.length); }
};
struct BookPart : Document {  // one section of a book
    int section = 0;
    std::vector<std::pair<int, uint32_t>> chapters;  // those that begin here: number and place in the text
    std::string error;
};
constexpr int kTextSizes = 4;
constexpr uint32_t kEnd = UINT32_MAX;  // as a place in the text: the last page
extern const Font* const kBodyFonts[kTextSizes];
std::shared_ptr<const Document> layoutNote(int64_t id, const std::string& path, const std::string& changed, const std::string& markdown, int size);
// chapters: number and anchor of those that begin in this section
std::shared_ptr<const BookPart> layoutBook(int64_t id, int section, const Blocks& blocks, const std::vector<std::pair<int, std::string>>& chapters, int size);
// One question to Muse and its answer. Any of the texts may be empty.
std::shared_ptr<const Document> layoutTalk(int64_t id, const std::string& you, const std::string& muse, const std::string& error, int size);
void drawPage(Canvas& c, const Document& d, int page);
void checkbox(Canvas& c, int x, int y, int side, bool done, bool black = true);  // y is the middle
