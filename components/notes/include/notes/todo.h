#pragma once
#include <string>
#include <vector>

// The todo file: a Markdown note with headings and checkboxes.
namespace notes {
struct Todo {
    std::string line;     // exactly as in the file, without the line ending
    std::string text;     // to show
    std::string heading;  // the one above it
    int indent = 0;
    bool done = false;
    bool twice = false;   // the same line appears again, so ticking could hit the wrong one
};
std::vector<Todo> parseTodos(const std::string& markdown);

// One tick or untick, waiting to be sent.
struct Edit {
    std::string from, to;  // whole lines
    bool operator==(const Edit& o) const { return from == o.from && to == o.to; }
};
std::string toggled(const std::string& line);  // "" if it has no checkbox to change

// What the server last had, plus the edits it hasn't got yet.
class TodoFile {
public:
    std::string base;
    std::vector<Edit> edits;
    std::string shown() const;
    bool toggle(const std::string& line);  // false: not there, or there twice
    // The server now has `content`, which includes `sent`. The person may have changed their mind meanwhile.
    void accepted(const Edit& sent, const std::string& content);
    void rejected(const Edit& e);
    std::string packEdits() const;
    void unpackEdits(const std::string& s);
};

enum class Match { Ready, AlreadyDone, Gone, Twice };
// Finds a piece of `content` that appears once and contains the line, so the server can't change the wrong one.
Match prepare(const std::string& content, const Edit& e, std::string& find, std::string& replace);
}  // namespace notes
