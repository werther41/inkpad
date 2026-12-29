#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "books/shelf.h"

// Adding and deleting books from a browser: what is allowed, and the answers. No hardware and no sockets, so a Mac can run it too.
class BookWeb {
public:
    static constexpr int64_t kMaxBytes = 100 * 1024 * 1024, kMaxMarkdown = 4 * 1024 * 1024;

    class Card {
    public:
        virtual ~Card() = default;
        virtual std::shared_ptr<const books::Shelf> shelf() = 0;  // null: not read yet
        virtual int64_t freeBytes() = 0;                          // -1: no card
        virtual bool names(std::vector<std::string>& out) = 0;    // files right in the books folder
        // An upload goes to one temporary file, which then takes the place of `name`.
        virtual bool begin() = 0;
        virtual bool append(const void* data, size_t size) = 0;
        virtual bool finish(const std::string& name) = 0;
        virtual void discard() = 0;
        virtual bool remove(const std::string& path) = 0;
        virtual void changed(int64_t id) = 0;  // looks at the card again, and returns when the shelf shows it
    };
    struct Request {
        std::string method, path, query, code;
        int64_t length = 0;
        std::function<int(char*, size_t)> read;  // 0 or less: the connection broke
    };
    struct Answer {
        int status = 200;
        std::string json;
    };
    struct State {  // for the screen
        std::string receiving, last, error;
        int added = 0;
        int64_t newest = 0;  // the book added last
    };

    BookWeb(Card& card, std::string code, std::function<void()> stateChanged) : card_(card), code_(std::move(code)), stateChanged_(std::move(stateChanged)) {}
    Answer handle(const Request& r);  // one at a time
    State state() const;

private:
    struct Target {
        std::string name, problem;
        int status = 200;
        bool exists = false;
    };
    Target target(const Request& r, int64_t bytes);
    Answer list();
    Answer add(const Request& r);
    Answer remove(const Request& r);
    void show(const std::function<void(State&)>& f);
    Card& card_;
    const std::string code_;
    const std::function<void()> stateChanged_;
    int wrong_ = 0;
    mutable std::mutex mutex_;
    State state_;
};

// A name the card can hold, from whatever the browser sent. Empty if nothing usable is left.
std::string bookFileName(const std::string& sent);
