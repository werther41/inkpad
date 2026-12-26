#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// The books on the card, and how far each has been read.
namespace books {
struct Entry {
    int64_t id = 0;       // made from the path
    std::string path;     // below the books folder
    int64_t bytes = 0;
    std::string title, author, error;
    bool known = false;   // title and author have been read
    bool here = true;     // on the card now. The place in a book that went away is kept.
    int section = 0;
    uint32_t offset = 0;  // letters into the section
    int percent = 0;
    int64_t opened = 0;   // when it was last read; 0 = never
};
struct Shelf {
    std::vector<Entry> list;  // read last first, then by title
    const Entry* find(int64_t id) const;
    Entry* find(int64_t id);
    void adopt(const std::vector<std::pair<std::string, int64_t>>& files);  // what is on the card now: paths and sizes
    void sort();
    int count() const;        // books that are here
    std::string pack() const;
    static bool unpack(const std::string& json, Shelf& out);
};
int64_t idOf(const std::string& path);  // never 0
}  // namespace books
