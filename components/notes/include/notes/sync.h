#pragma once
#include <string>
#include "notes/library.h"
#include "notes/todo.h"

// Keeps the copies on the SD card up to date with a Fast Note Sync server. The network, the card and the
// rest of the app are behind interfaces, so all of this is tested on the Mac.
namespace notes {
struct Config {
    std::string vault, todoPath;
    std::vector<std::string> folders;
};

class Api {
public:
    virtual ~Api() = default;
    // Sends one request; `body` empty means GET. Returns the HTTP status, 0 if there was no complete answer.
    virtual int call(const std::string& path, const std::string& body, std::string& reply) = 0;
};

class Files {  // in the notes folder; a write either finishes or leaves the old file
public:
    virtual ~Files() = default;
    virtual bool read(const std::string& name, std::string& out) = 0;
    virtual bool write(const std::string& name, const std::string& data) = 0;
    virtual void remove(const std::string& name) = 0;
};

class Host {  // the todo file belongs to the app, because the person can tick things during a sync
public:
    virtual ~Host() = default;
    virtual bool cancelled() = 0;
    virtual void progress(int done, int total) = 0;
    virtual void publish(const Library& l) = 0;
    virtual std::vector<Edit> edits() = 0;
    virtual bool accepted(const Edit& e, const std::string& content) = 0;  // false: couldn't be saved
    virtual bool rejected(const Edit& e) = 0;
    virtual bool todoContent(const std::string& content) = 0;
};

struct SyncResult {
    std::string error;    // empty: worked
    std::string notice;   // worked, but the person should know
    int fetched = 0, removed = 0;
};

constexpr const char* kIndexFile = "index.txt";
constexpr size_t kMaxNote = 512 * 1024;
std::string noteFile(int64_t id);
std::string urlEscape(const std::string& s);
// `library` is what the card holds and is updated in place.
SyncResult sync(const Config& c, Api& api, Files& files, Host& host, Library& library);
}  // namespace notes
