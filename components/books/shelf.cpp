#include "books/shelf.h"
#include <algorithm>
#include <map>
#include "books/book.h"
#include "notes/server.h"

namespace books {
namespace {
constexpr size_t kMaxBooks = 1000, kMaxGone = 200;
char low(char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); }
bool before(const std::string& a, const std::string& b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) { return static_cast<uint8_t>(low(x)) < static_cast<uint8_t>(low(y)); });
}
}  // namespace

int64_t idOf(const std::string& path) {
    uint64_t h = 14695981039346656037u;
    for (char c : path) h = (h ^ static_cast<uint8_t>(c)) * 1099511628211u;
    h &= 0x1FFFFFFFFFFFFF;  // 53 bits, which JSON numbers keep exactly
    return h ? static_cast<int64_t>(h) : 1;
}

const Entry* Shelf::find(int64_t id) const {
    for (const auto& e : list)
        if (e.id == id) return &e;
    return nullptr;
}
Entry* Shelf::find(int64_t id) { return const_cast<Entry*>(static_cast<const Shelf*>(this)->find(id)); }

int Shelf::count() const {
    return static_cast<int>(std::count_if(list.begin(), list.end(), [](const Entry& e) { return e.here; }));
}

void Shelf::sort() {
    std::stable_sort(list.begin(), list.end(), [](const Entry& a, const Entry& b) {
        if (a.here != b.here) return a.here;
        if (a.opened != b.opened) return a.opened > b.opened;
        return before(a.title, b.title);
    });
}

void Shelf::adopt(const std::vector<std::pair<std::string, int64_t>>& files) {
    std::map<int64_t, Entry> old;
    for (auto& e : list) old[e.id] = std::move(e);
    list.clear();
    for (const auto& [path, bytes] : files) {
        if (!isBook(path) || list.size() >= kMaxBooks) continue;
        Entry e;
        if (const auto it = old.find(idOf(path)); it != old.end()) e = std::move(it->second), old.erase(it);
        if (e.path != path || e.bytes != bytes) e.known = false, e.error.clear();  // new or replaced; the place read is kept
        e.id = idOf(path), e.path = path, e.bytes = bytes, e.here = true;
        if (!e.known) e.title = path.substr(path.rfind('/') + 1), e.title.resize(e.title.rfind('.')), e.author.clear();
        list.push_back(std::move(e));
    }
    size_t gone = 0;
    for (auto& [id, e] : old)
        if (e.opened && gone++ < kMaxGone) e.here = false, list.push_back(std::move(e));
    sort();
}

std::string Shelf::pack() const {
    const notes::Json root(cJSON_CreateObject());
    cJSON* a = cJSON_AddArrayToObject(root.get(), "books");
    for (const auto& e : list) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "path", e.path.c_str());
        cJSON_AddNumberToObject(o, "bytes", static_cast<double>(e.bytes));
        cJSON_AddStringToObject(o, "title", e.title.c_str());
        if (!e.author.empty()) cJSON_AddStringToObject(o, "author", e.author.c_str());
        if (!e.error.empty()) cJSON_AddStringToObject(o, "error", e.error.c_str());
        cJSON_AddBoolToObject(o, "known", e.known);
        if (!e.here) cJSON_AddBoolToObject(o, "gone", true);
        if (e.opened) {
            cJSON_AddNumberToObject(o, "section", e.section);
            cJSON_AddNumberToObject(o, "offset", e.offset);
            cJSON_AddNumberToObject(o, "percent", e.percent);
            cJSON_AddNumberToObject(o, "opened", static_cast<double>(e.opened));
        }
        cJSON_AddItemToArray(a, o);
    }
    return notes::print(root.get());
}

bool Shelf::unpack(const std::string& json, Shelf& out) {
    out.list.clear();
    const notes::Json root(cJSON_Parse(json.c_str()));
    const cJSON* a = notes::get(root.get(), "books");
    if (!cJSON_IsArray(a)) return false;
    const cJSON* o;
    cJSON_ArrayForEach(o, a) {
        Entry e;
        if (!notes::text(o, "path", e.path) || e.path.empty() || out.list.size() >= kMaxBooks + kMaxGone) continue;
        e.id = idOf(e.path);
        if (out.find(e.id)) continue;
        notes::text(o, "title", e.title);
        notes::text(o, "author", e.author);
        notes::text(o, "error", e.error);
        e.bytes = notes::number(o, "bytes");
        e.known = cJSON_IsTrue(notes::get(o, "known"));
        e.here = !cJSON_IsTrue(notes::get(o, "gone"));
        e.section = static_cast<int>(std::clamp<int64_t>(notes::number(o, "section"), 0, 100000));
        e.offset = static_cast<uint32_t>(std::clamp<int64_t>(notes::number(o, "offset"), 0, INT32_MAX));
        e.percent = static_cast<int>(std::clamp<int64_t>(notes::number(o, "percent"), 0, 100));
        e.opened = std::max<int64_t>(0, notes::number(o, "opened"));
        if (e.title.empty()) e.title = e.path;
        out.list.push_back(std::move(e));
    }
    out.sort();
    return true;
}
}  // namespace books
