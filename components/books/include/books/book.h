#pragma once
#include <memory>
#include <string>
#include <vector>
#include "books/block.h"
#include "books/zip.h"

// EPUB and Markdown books. A book is a row of sections, each short enough to lay out in one go.
namespace books {
struct Section {
    std::string file;       // inside the EPUB
    uint32_t from, to;      // which part of that file. Very long files are cut into several sections.
};
struct Chapter {            // a line of the table of contents
    std::string title, anchor;
    int section = 0, depth = 0;
};
struct Book {
    int64_t id = 0;
    std::string title, author;
    bool markdown = false;
    std::vector<Section> sections;  // never empty once opened
    std::vector<Chapter> chapters;  // in reading order
    Zip zip;
    uint64_t before(int section) const;  // bytes in the sections before this one
};
bool isBook(const std::string& path);
// Both return what went wrong, for the person, or "".
std::string open(Source& s, const std::string& path, Book& b);
std::string read(Source& s, const Book& b, int section, Blocks& out);
std::string details(Source& s, const std::string& path, std::string& title, std::string& author);  // quicker than open()
}  // namespace books
