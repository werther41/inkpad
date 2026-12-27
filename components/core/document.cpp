#include "core/document.h"
#include <algorithm>
#include "core/text.h"
#include "notes/library.h"

namespace {
constexpr int M = 24, kBottom = kHeight - 62, kNoteTop = 64, kBookTop = 52, kTalkTop = 118, kTalkBottom = kHeight - 132, kMaxPages = 6000;
int stepOf(const Font& f) { return (f.ascent + f.descent) * 21 / 20; }
const Font* const kHeadFonts[kTextSizes] = {&fonts::b26, &fonts::b30, &fonts::b34, &fonts::b42};

class Layout {
public:
    Layout(Document& d, int size, int top, int bottom = kBottom) : d_(d), size_(size), top_(top), y_(top), bottom_(bottom) { d_.pages.push_back(0); }
    void gap(int px) {
        if (!empty()) y_ += px;
    }
    // Keeps `together` pixels on one page, so a heading isn't left alone at the bottom.
    void add(const std::string& text, const Font& f, int indent = 0, DocLine::Mark mark = DocLine::None, bool quote = false, int together = 0) {
        const int step = stepOf(f), x = M + indent;
        if (y_ + step + together > bottom_) page();
        for (const auto& l : wrapText(text, f, kWidth - M - x)) {
            if (y_ + step > bottom_) page();
            if (full_) return;
            push(x, y_ + step / 2, f, l, step, mark, quote);
            mark = DocLine::None;
            y_ += step;
        }
    }
    void rule() {
        if (y_ + 24 > bottom_) page();
        if (full_) return;
        push(M, y_ + 12, fonts::r26, "", 24, DocLine::Rule, false);
        y_ += 24;
    }
    void block(const Block& b) {
        const Font &body = *kBodyFonts[size_], &head = *kHeadFonts[size_];
        const int half = stepOf(body) / 2, mark = body.ascent + 10, quote = b.quote ? 22 : 0;
        switch (b.kind) {
            case Block::Text: add(b.text, body, quote, DocLine::None, b.quote); break;
            case Block::Heading:
                gap(half / 2);
                add(b.text, b.level <= 2 ? head : *(size_ ? kHeadFonts[size_ - 1] : &fonts::b24), quote, DocLine::None, b.quote, stepOf(body));
                break;
            case Block::Item:
                add(b.text, body, quote + b.level * 24 + (b.mark == Block::None ? 0 : b.mark == Block::Bullet ? 28 : mark + 6), static_cast<DocLine::Mark>(b.mark), b.quote);
                break;
            case Block::More: add(b.text, body, quote + b.level * 24 + 28, DocLine::None, b.quote); break;
            case Block::Code: add(b.text, fonts::r26, quote + 12, DocLine::None, b.quote); break;
            case Block::Row: add(b.text, body, quote, DocLine::None, b.quote); break;
            case Block::Rule: rule(); break;
        }
        gap(b.after % Block::Half * 4 + b.after / Block::Half * half);
    }
    bool full() const { return full_; }
    void finish(const char* cut) {
        if (full_) {
            d_.lines.resize(d_.pages.back());
            push(M, top_ + 22, fonts::r26, cut, stepOf(fonts::r26), DocLine::None, false);
        }
        if (d_.pages.size() > 1 && empty()) d_.pages.pop_back();
        d_.text.shrink_to_fit();
        d_.lines.shrink_to_fit();
    }

private:
    bool empty() const { return d_.pages.back() == d_.lines.size(); }
    void push(int x, int y, const Font& f, const std::string& text, int step, DocLine::Mark mark, bool quote) {
        d_.lines.push_back({static_cast<int16_t>(x), static_cast<int16_t>(y), &f, static_cast<uint32_t>(d_.text.size()), static_cast<uint16_t>(text.size()),
                            static_cast<int16_t>(step), mark, quote});
        d_.text += text;
        d_.text += ' ';
    }
    void page() {
        if (empty()) return;
        if (d_.count() >= kMaxPages) {
            full_ = true;
            return;
        }
        d_.pages.push_back(static_cast<uint32_t>(d_.lines.size()));
        y_ = top_;
    }
    Document& d_;
    int size_, top_, y_, bottom_;
    bool full_ = false;
};
}  // namespace

const Font* const kBodyFonts[kTextSizes] = {&fonts::r26, &fonts::r30, &fonts::r34, &fonts::r38};

uint32_t Document::start(int page) const {
    if (page <= 0) return 0;  // so that the place 0 is always on the first page
    return page < count() && pages[page] < lines.size() ? lines[pages[page]].start : static_cast<uint32_t>(text.size());
}
uint32_t Document::end(int page) const { return page + 1 < count() ? start(page + 1) : static_cast<uint32_t>(text.size()); }
int Document::pageAt(uint32_t offset) const {
    int low = 0, high = count() - 1;
    while (low < high) {
        const int mid = (low + high + 1) / 2;
        if (start(mid) <= offset) low = mid;
        else high = mid - 1;
    }
    return low;
}

std::shared_ptr<const Document> layoutNote(int64_t id, const std::string& path, const std::string& changed, const std::string& s, int size) {
    auto d = std::make_shared<Document>();
    size = std::clamp(size, 0, kTextSizes - 1);
    d->id = id;
    d->size = size;
    d->title = notes::titleOf(path);
    d->folder = notes::folderOf(path);
    Layout out(*d, size, kNoteTop);
    out.add(d->title, fonts::b42);
    if (!changed.empty()) out.add(changed, fonts::r22);
    out.gap(12);
    for (const auto& b : markdownBlocks(s).list) {
        if (out.full()) break;
        out.block(b);
    }
    out.finish("This note is too long to show the rest.");
    return d;
}

std::shared_ptr<const BookPart> layoutBook(int64_t id, int section, const Blocks& blocks, const std::vector<std::pair<int, std::string>>& chapters, int size) {
    auto d = std::make_shared<BookPart>();
    size = std::clamp(size, 0, kTextSizes - 1);
    d->id = id;
    d->size = size;
    d->section = section;
    Layout out(*d, size, kBookTop);
    std::vector<uint32_t> at;  // where each block begins
    for (const auto& b : blocks.list) {
        if (out.full()) break;
        at.push_back(static_cast<uint32_t>(d->text.size()));
        out.block(b);
    }
    out.finish("This chapter is too long to show the rest.");
    for (const auto& [chapter, anchor] : chapters) {
        uint32_t place = 0;
        if (!anchor.empty())
            for (const auto& [name, block] : blocks.anchors)
                if (name == anchor) {
                    place = block < at.size() ? at[block] : at.empty() ? 0 : at.back();
                    break;
                }
        d->chapters.push_back({chapter, place});
    }
    std::stable_sort(d->chapters.begin(), d->chapters.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    return d;
}

std::shared_ptr<const Document> layoutTalk(int64_t id, const std::string& you, const std::string& muse, const std::string& error, int size) {
    auto d = std::make_shared<Document>();
    size = std::clamp(size, 0, kTextSizes - 1);
    d->id = id;
    d->size = size;
    Layout out(*d, size, kTalkTop, kTalkBottom);
    if (!you.empty()) {
        out.add("You", fonts::b24);
        out.add(you, *kBodyFonts[size]);
    }
    if (!muse.empty() || !error.empty()) {
        if (!you.empty()) out.rule();
        out.add("Muse", fonts::b24, 0, DocLine::None, false, stepOf(*kBodyFonts[size]));
        for (const auto& b : markdownBlocks(muse).list) {
            if (out.full()) break;
            out.block(b);
        }
        if (!error.empty()) out.add(error, fonts::b26);
    }
    out.finish("This answer is too long to show the rest.");
    return d;
}

void checkbox(Canvas& c, int x, int y, int side, bool done, bool black) {
    const int top = y - side / 2;
    c.fill(x, top, side, side, black);
    c.fill(x + 3, top + 3, side - 6, side - 6, !black);
    if (!done) return;
    c.line(x + side / 5 + 1, y + 1, x + side * 2 / 5 + 1, y + side / 4, 3, black);
    c.line(x + side * 2 / 5 + 1, y + side / 4, x + side - side / 5 - 1, y - side / 4, 3, black);
}

void drawPage(Canvas& c, const Document& d, int page) {
    if (page < 0 || page >= d.count()) return;
    const uint32_t end = page + 1 < d.count() ? d.pages[page + 1] : static_cast<uint32_t>(d.lines.size());
    for (uint32_t i = d.pages[page]; i < end; i++) {
        const DocLine& l = d.lines[i];
        const int side = l.font->ascent + 2;
        switch (l.mark) {
            case DocLine::Bullet: c.fill(l.x - 20, l.y - 3, 8, 8); break;
            case DocLine::Open:
            case DocLine::Done: checkbox(c, l.x - side - 12, l.y, side, l.mark == DocLine::Done); break;
            case DocLine::Rule: c.fill(M, l.y, kWidth - 2 * M, 2); break;
            case DocLine::None: break;
        }
        if (l.quote) c.fill(M, l.y - l.step / 2, 6, l.step);
        c.text(l.x, l.y, std::string(d.line(l)), *l.font);
    }
}
