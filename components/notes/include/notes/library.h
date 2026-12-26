#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The copies of the notes kept on the SD card. No hardware in here.
namespace notes {
struct Note {
    int64_t id = 0;       // the server's number; the copy is <id>.md
    std::string path;     // "Projects/Kitchen shelf plan.md"
    int64_t changed = 0;  // milliseconds, set by whoever edited it
    int64_t stamp = 0;    // milliseconds, set by the server at every change
    int64_t version = 0;
    std::string excerpt;
};

struct Folder {
    std::string path;
    int count = 0;
};

struct Library {
    std::vector<Note> notes;  // newest first
    void sort();
    const Note* find(int64_t id) const;
    std::vector<Folder> folders() const;  // by name
    std::string pack() const;
    static bool unpack(const std::string& s, Library& out);  // false: unreadable, sync again
};

std::string titleOf(const std::string& path);   // no folder, no .md
std::string folderOf(const std::string& path);  // "" at the top of the vault
bool isMarkdown(const std::string& path);
std::vector<std::string> splitFolders(const std::string& setting);  // "Inbox, Projects"
bool inFolders(const std::string& path, const std::vector<std::string>& folders);  // no folders: everything
std::string excerptOf(const std::string& markdown);
std::string plain(const std::string& inlineMarkdown);  // without **, links and so on
std::string cutUtf8(const std::string& s, size_t bytes);  // never splits a character
size_t bodyStart(const std::string& markdown);  // after the properties block
}  // namespace notes
