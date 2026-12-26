#include "core/reader.h"
#include <algorithm>

std::shared_ptr<const BookPart> Reader::part(int section, int size) {
    for (size_t i = 0; i < made_.size(); i++)
        if (made_[i]->section == section && made_[i]->size == size) {
            std::rotate(made_.begin() + i, made_.begin() + i + 1, made_.end());
            return made_.back();
        }
    if (made_.size() >= 3) made_.erase(made_.begin());
    const auto file = files_(path_);
    Blocks blocks;
    const std::string error = file ? books::read(*file, *book_, section, blocks) : "The SD card can't be read.";
    if (!error.empty()) {  // the rest of the book may still be fine
        blocks = {};
        blocks.list.push_back({});
        blocks.list.back().text = error;
    }
    std::vector<std::pair<int, std::string>> chapters;
    for (int i = 0; i < static_cast<int>(book_->chapters.size()); i++)
        if (book_->chapters[i].section == section) chapters.push_back({i, book_->chapters[i].anchor});
    auto p = layoutBook(book_->id, section, blocks, chapters, size);
    if (error.empty()) made_.push_back(p);  // try again next time
    return p;
}

Reading Reader::open(const App::BookRequest& r, const std::string& path, int size) {
    Reading out;
    out.request = r.number;
    size = std::clamp(size, 0, kTextSizes - 1);
    next_ = -1;
    if (!book_ || book_->id != r.id || path != path_) {
        book_.reset();
        made_.clear();
        auto b = std::make_shared<books::Book>();
        const auto file = files_(path);
        out.error = file ? books::open(*file, path, *b) : "This book isn't on the SD card any more.";
        if (!out.error.empty()) return out;
        b->id = r.id;
        path_ = path;
        book_ = b;
    }
    out.book = book_;
    const int count = static_cast<int>(book_->sections.size());
    const bool chapter = r.chapter >= 0 && r.chapter < static_cast<int>(book_->chapters.size());
    const int section = std::clamp(chapter ? book_->chapters[r.chapter].section : r.section, 0, count - 1);
    out.part = part(section, size);
    out.offset = r.offset;
    if (chapter) {
        out.offset = 0;
        for (const auto& [number, place] : out.part->chapters)
            if (number == r.chapter) out.offset = place;
    }
    // Go past sections without any text; at the end of the book turn around.
    int step = r.offset == kEnd && !chapter ? -1 : 1;
    for (int turns = 0, at = section; out.part->lines.empty() && turns < 2;) {
        at += step;
        if (at < 0 || at >= count) {
            turns++;
            step = -step;
            at = section;
            continue;
        }
        const auto p = part(at, size);
        if (p->lines.empty()) continue;
        out.part = p;
        out.offset = step < 0 ? kEnd : 0;
    }
    if (out.offset == kEnd) out.offset = out.part->start(out.part->count() - 1);
    if (out.part->section + 1 < count) next_ = out.part->section + 1, size_ = size;
    return out;
}

void Reader::prepare() {
    const int section = next_;
    next_ = -1;
    if (section >= 0 && book_) part(section, size_);
}
