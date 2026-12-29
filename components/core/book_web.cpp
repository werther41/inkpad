#include "core/book_web.h"
#include <algorithm>
#include <cstdlib>
#include "books/book.h"
#include "core/form.h"
#include "notes/library.h"
#include "notes/server.h"

namespace {
constexpr int kMaxWrong = 10;
constexpr size_t kPiece = 32 * 1024, kMaxName = 120;
constexpr int64_t kSpare = 20 * 1024 * 1024;  // left free for notes and recordings
constexpr const char* kCardProblem = "The SD card can't be written.";

bool validUtf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<uint8_t>(s[i]);
        const int more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : -1;
        if (more < 0 || i + more >= s.size()) return false;
        for (int k = 1; k <= more; k++)
            if ((static_cast<uint8_t>(s[i + k]) & 0xC0) != 0x80) return false;
        const auto next = more ? static_cast<uint8_t>(s[i + 1]) : 0;
        if ((c == 0xE0 && next < 0xA0) || (c == 0xED && next > 0x9F) || (c == 0xF0 && next < 0x90) || (c == 0xF4 && next > 0x8F)) return false;
        i += more + 1;
    }
    return true;
}

// The card doesn't tell capital letters from small ones.
bool sameName(const std::string& a, const std::string& b) {
    const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](char x, char y) { return low(x) == low(y); });
}

BookWeb::Answer say(int status, const std::string& error, bool exists = false) {
    const notes::Json o(cJSON_CreateObject());
    if (!error.empty()) cJSON_AddStringToObject(o.get(), "error", error.c_str());
    if (exists) cJSON_AddBoolToObject(o.get(), "exists", true);
    return {status, notes::print(o.get())};
}

std::string size(int64_t bytes) { return std::to_string(bytes / (1024 * 1024)) + " MB"; }
}  // namespace

std::string bookFileName(const std::string& sent) {
    if (!validUtf8(sent)) return "";
    std::string s = sent.substr(sent.find_last_of("/\\") + 1), out;  // npos + 1 is 0
    s.erase(0, std::min(s.find_first_not_of(" ._"), s.size()));     // such names are hidden, or left out of the list
    if (!books::isBook(s)) return "";
    const size_t dot = s.rfind('.');
    for (char c : s.substr(0, dot)) {
        if (static_cast<uint8_t>(c) < ' ' || c == 0x7F) continue;
        if (std::string(":*?\"<>|").find(c) != std::string::npos) c = ' ';
        if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
        out += c;
    }
    out.erase(0, std::min(out.find_first_not_of(" ._"), out.size()));  // again, where something else was in front
    if (out.size() > kMaxName) out = notes::cutUtf8(out, kMaxName);
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    return out.empty() ? "" : out + s.substr(dot);
}

BookWeb::State BookWeb::state() const {
    std::lock_guard lock(mutex_);
    return state_;
}

void BookWeb::show(const std::function<void(State&)>& f) {
    {
        std::lock_guard lock(mutex_);
        f(state_);
    }
    if (stateChanged_) stateChanged_();
}

BookWeb::Answer BookWeb::handle(const Request& r) {
    if (wrong_ >= kMaxWrong) return say(429, "Too many wrong codes. On inkpad, leave Add books and open it again for a new code.");
    if (r.code != code_) {
        wrong_++;
        return say(403, "That isn't the code on inkpad's screen.");
    }
    if (r.path == "/books" && r.method == "GET") return list();
    if (r.path == "/check" && r.method == "GET") {
        std::string bytes;
        formField(r.query, "bytes", bytes);
        const Target t = target(r, strtoll(bytes.c_str(), nullptr, 10));
        return say(t.status, t.problem, t.exists);
    }
    if (r.path == "/books" && r.method == "PUT") return add(r);
    if (r.path == "/books" && r.method == "DELETE") return remove(r);
    return say(404, "There is nothing here.");
}

BookWeb::Answer BookWeb::list() {
    const auto shelf = card_.shelf();
    const notes::Json o(cJSON_CreateObject());
    cJSON_AddNumberToObject(o.get(), "free", static_cast<double>(std::max<int64_t>(0, card_.freeBytes() - kSpare)));
    cJSON* a = cJSON_AddArrayToObject(o.get(), "books");
    if (shelf)
        for (const auto& e : shelf->list) {
            if (!e.here) continue;
            cJSON* b = cJSON_CreateObject();
            cJSON_AddStringToObject(b, "id", std::to_string(e.id).c_str());
            cJSON_AddStringToObject(b, "path", e.path.c_str());
            cJSON_AddStringToObject(b, "title", e.title.c_str());
            cJSON_AddStringToObject(b, "author", e.author.c_str());
            cJSON_AddStringToObject(b, "problem", e.error.c_str());
            cJSON_AddNumberToObject(b, "bytes", static_cast<double>(e.bytes));
            cJSON_AddNumberToObject(b, "percent", e.opened ? e.percent : -1);
            cJSON_AddBoolToObject(b, "known", e.known);
            cJSON_AddItemToArray(a, b);
        }
    return {200, notes::print(o.get())};
}

BookWeb::Target BookWeb::target(const Request& r, int64_t bytes) {
    Target t;
    const auto no = [&](int status, const std::string& why) {
        t.status = status, t.problem = why;
        return t;
    };
    std::string sent, replace;
    formField(r.query, "name", sent);
    t.name = bookFileName(sent);
    if (t.name.empty()) return no(415, "inkpad reads EPUB and Markdown files (.epub, .md).");
    if (bytes <= 0) return no(400, "This file is empty.");
    const bool epub = sameName(t.name.substr(t.name.rfind('.')), ".epub");
    if (const int64_t most = epub ? kMaxBytes : kMaxMarkdown; bytes > most) return no(413, "This file is larger than " + size(most) + ", which is too much for inkpad.");
    const int64_t free = card_.freeBytes();
    std::vector<std::string> names;
    if (free < 0 || !card_.names(names)) return no(500, "inkpad can't find its SD card.");
    if (bytes > free - kSpare) return no(507, "There isn't enough room on the SD card.");
    for (const auto& n : names)
        if (sameName(n, t.name)) t.name = n, t.exists = true;  // keeps the name, and with it the place read
    formField(r.query, "replace", replace);
    if (t.exists && replace != "1") return no(409, "inkpad already has a file with this name.");
    return t;
}

BookWeb::Answer BookWeb::add(const Request& r) {
    const Target t = target(r, r.length);
    if (t.status != 200) return say(t.status, t.problem, t.exists);
    show([&](State& s) { s.receiving = t.name, s.error.clear(); });
    const auto failed = [&](int status, const char* why) {
        card_.discard();
        show([&](State& s) { s.receiving.clear(), s.error = why; });
        return say(status, why);
    };
    if (!card_.begin()) return failed(500, kCardProblem);
    std::vector<char> piece(kPiece);
    for (int64_t left = r.length; left > 0;) {
        size_t have = 0;
        const size_t want = static_cast<size_t>(std::min<int64_t>(left, kPiece));
        while (have < want) {
            const int n = r.read(piece.data() + have, want - have);
            if (n <= 0) return failed(400, "The upload stopped before the end. Nothing was changed.");
            have += n;
        }
        if (!card_.append(piece.data(), have)) return failed(500, kCardProblem);
        left -= have;
    }
    if (!card_.finish(t.name)) return failed(500, kCardProblem);
    const int64_t id = books::idOf(t.name);
    card_.changed(id);
    show([&](State& s) { s.receiving.clear(), s.last = t.name, s.added++, s.newest = id; });
    return say(200, "");
}

BookWeb::Answer BookWeb::remove(const Request& r) {
    std::string id;
    formField(r.query, "id", id);
    // Only what is in the list, so no other file can be named.
    const auto shelf = card_.shelf();
    const books::Entry* e = shelf ? shelf->find(strtoll(id.c_str(), nullptr, 10)) : nullptr;
    if (!e || !e->here) return say(404, "This book isn't on inkpad any more.");
    if (!card_.remove(e->path)) return say(500, kCardProblem);
    card_.changed(e->id);
    show([&](State& s) {
        if (s.newest == e->id) s.newest = 0, s.last.clear();
        s.error.clear();
    });
    return say(200, "");
}
