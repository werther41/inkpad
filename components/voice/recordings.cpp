#include "voice/recordings.h"
#include <algorithm>
#include <cstring>
#include <map>
#include "notes/server.h"
#include "voice/wav.h"

namespace voice {
namespace {
constexpr int64_t kKeepSeconds = 30 * 24 * 3600;
constexpr int kMaxTries = 3;

std::string stamp(const Recording& r, const char* format) {
    const time_t t = static_cast<time_t>(r.when);
    struct tm tm;
    localtime_r(&t, &tm);
    char b[40];
    strftime(b, sizeof b, format, &tm);
    return b;
}

std::string body(const Config& c, const std::string& path, const std::string& content, bool create) {
    const notes::Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "vault", c.notes.vault.c_str());
    cJSON_AddStringToObject(j.get(), "path", path.c_str());
    cJSON_AddStringToObject(j.get(), "content", content.c_str());
    if (create) cJSON_AddBoolToObject(j.get(), "createOnly", true);
    return notes::print(j.get());
}
std::string where(const Config& c, const std::string& path) {
    return "/api/note?vault=" + notes::urlEscape(c.notes.vault) + "&path=" + notes::urlEscape(path);
}

enum class Sent { Yes, Later, Stop };  // Stop: the server can't be used now, so don't try the others either

Sent sendNote(const Config& c, notes::Api& api, Host& host, Recording& r) {
    const std::string content = noteText(r), mark = content.substr(0, content.find('\n', 4) + 1);  // the "recorded:" line
    const std::string base = "Inbox/" + fileName(r.title, r);
    for (int n = 1; n <= 20; n++) {
        if (host.cancelled()) return Sent::Stop;
        const std::string path = r.path.empty() ? base + (n > 1 ? " " + std::to_string(n) : "") + ".md" : r.path;
        const notes::Answer there = notes::ask(api, where(c, path));
        if (there.ok) {
            std::string old;
            // Ours, from a try whose answer was lost? It may have been edited since.
            if (notes::text(there.data, "content", old) && old.compare(0, mark.size(), mark) == 0) return r.path = path, Sent::Yes;
            r.path.clear();  // someone else's
            continue;
        }
        if (there.code != notes::kNotFound) return r.error = there.error, Sent::Stop;
        const std::string send = body(c, path, content, true);
        if (send.empty()) return r.error = "Not enough memory.", Sent::Stop;
        r.path = path;
        if (!host.update(r)) return Sent::Later;
        const notes::Answer a = notes::ask(api, "/api/note", send);
        if (a.ok) return Sent::Yes;
        r.error = a.error;
        return Sent::Stop;  // next time it looks whether this one arrived
    }
    r.error = "There are too many notes with this name.";
    return Sent::Later;
}

int countLine(const std::string& s, const std::string& line) {
    int n = 0;
    for (size_t from = 0; from <= s.size();) {
        size_t end = std::min(s.find('\n', from), s.size());
        const size_t size = end > from && s[end - 1] == '\r' ? end - from - 1 : end - from;
        n += size == line.size() && s.compare(from, size, line) == 0;
        from = end + 1;
    }
    return n;
}
int countItem(const std::string& s, const std::string& item) { return countLine(s, "- [ ] " + item) + countLine(s, "- [x] " + item); }

Sent sendTodos(const Config& c, notes::Api& api, Host& host, Recording& r) {
    if (c.notes.todoPath.empty()) return r.error = "Choose a todo file on the setup page first.", Sent::Later;
    const notes::Answer file = notes::ask(api, where(c, c.notes.todoPath));
    std::string content;
    if (file.code == notes::kNotFound) return r.error = "Your todo file wasn't found. Check its name in Setup.", Sent::Later;
    if (!file.ok || !notes::text(file.data, "content", content)) return r.error = file.ok ? notes::explain(200, 0) : file.error, Sent::Stop;
    // If the first one is there once more than before the last try, that try arrived. Some may be ticked by now.
    const bool arrived = r.before >= 0 && countItem(content, r.items[0]) > r.before;
    // The same open todo twice couldn't be ticked, so leave out what is on the list already.
    std::vector<std::string> fresh;
    for (const auto& i : r.items)
        if (!(arrived ? countItem(content, i) : countLine(content, "- [ ] " + i))) fresh.push_back(i);
    if (fresh.empty()) return host.todoContent(content), Sent::Yes;
    std::stable_partition(r.items.begin(), r.items.end(), [&](const std::string& i) { return std::find(fresh.begin(), fresh.end(), i) != fresh.end(); });
    const std::string eol = content.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string add = content.empty() || content.back() == '\n' ? "" : eol;
    for (const auto& i : fresh) add += "- [ ] " + i + eol;
    r.before = countItem(content, r.items[0]);
    if (!host.update(r)) return Sent::Later;
    const notes::Answer a = notes::ask(api, "/api/note/append", body(c, c.notes.todoPath, add, false));
    if (!a.ok) return r.error = a.error, Sent::Stop;
    if (notes::text(a.data, "content", content)) host.todoContent(content);
    return Sent::Yes;
}
}  // namespace

std::string Recording::name() const {
    if (kind != Kind::Todo) return title;
    std::string s;
    for (const auto& i : items) s += (s.empty() ? "" : ", ") + i;
    return s;
}

Recording* Recordings::find(int64_t id) {
    for (auto& r : list)
        if (r.id == id) return &r;
    return nullptr;
}
const Recording* Recordings::find(int64_t id) const { return const_cast<Recordings*>(this)->find(id); }

std::string Recordings::pack() const {
    const notes::Json j(cJSON_CreateObject());
    cJSON_AddNumberToObject(j.get(), "version", 1);
    cJSON* a = cJSON_AddArrayToObject(j.get(), "recordings");
    for (const auto& r : list) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddItemToArray(a, o);
        cJSON_AddNumberToObject(o, "id", static_cast<double>(r.id));
        cJSON_AddNumberToObject(o, "when", static_cast<double>(r.when));
        cJSON_AddNumberToObject(o, "seconds", r.seconds);
        cJSON_AddNumberToObject(o, "kind", static_cast<int>(r.kind));
        cJSON_AddNumberToObject(o, "stage", static_cast<int>(r.stage));
        cJSON_AddBoolToObject(o, "failed", r.failed);
        cJSON_AddNumberToObject(o, "tries", r.tries);
        cJSON_AddNumberToObject(o, "before", r.before);
        cJSON_AddStringToObject(o, "error", r.error.c_str());
        cJSON_AddStringToObject(o, "title", r.title.c_str());
        cJSON_AddStringToObject(o, "text", r.text.c_str());
        cJSON_AddStringToObject(o, "path", r.path.c_str());
        cJSON* items = cJSON_AddArrayToObject(o, "items");
        for (const auto& i : r.items) cJSON_AddItemToArray(items, cJSON_CreateString(i.c_str()));
    }
    return notes::print(j.get());
}

bool Recordings::unpack(const std::string& s, Recordings& out) {
    out.list.clear();
    const notes::Json j(cJSON_ParseWithLength(s.data(), s.size()));
    const cJSON* a = notes::get(j.get(), "recordings");
    if (notes::number(j.get(), "version") != 1 || !cJSON_IsArray(a)) return false;
    const cJSON* o;
    cJSON_ArrayForEach(o, a) {
        Recording r;
        r.id = notes::number(o, "id");
        const int64_t kind = notes::number(o, "kind"), stage = notes::number(o, "stage");
        if (r.id <= 0 || kind < 0 || kind > 2 || stage < 0 || stage > 2) continue;
        r.when = notes::number(o, "when");
        r.seconds = static_cast<int>(notes::number(o, "seconds"));
        r.kind = static_cast<Kind>(kind);
        r.stage = static_cast<Stage>(stage);
        r.failed = cJSON_IsTrue(notes::get(o, "failed"));
        r.tries = static_cast<int>(notes::number(o, "tries"));
        r.before = static_cast<int>(notes::number(o, "before"));
        notes::text(o, "error", r.error);
        notes::text(o, "title", r.title);
        notes::text(o, "text", r.text);
        notes::text(o, "path", r.path);
        const cJSON* i;
        cJSON_ArrayForEach(i, notes::get(o, "items")) if (cJSON_IsString(i)) r.items.push_back(i->valuestring);
        if (r.stage == Stage::Ready && r.kind == Kind::Todo && r.items.empty()) r.stage = Stage::Waiting;
        if (r.stage == Stage::Ready && r.kind == Kind::Muse && r.text.empty()) r.stage = Stage::Waiting;
        out.list.push_back(std::move(r));
    }
    std::sort(out.list.begin(), out.list.end(), [](const Recording& a, const Recording& b) { return a.id > b.id; });
    return true;
}

bool Recordings::adopt(const std::vector<std::pair<int64_t, int64_t>>& audio, bool readable) {
    std::map<int64_t, int64_t> files(audio.begin(), audio.end());
    // Without audio there is nothing left to do, except for text that wasn't sent yet.
    bool changed = std::erase_if(list, [&](const Recording& r) { return !files.count(r.id) && r.stage != Stage::Ready; }) > 0;
    for (const auto& [id, size] : files) {
        if (find(id)) continue;
        Recording r;
        r.id = id;
        r.when = id > 1600000000 ? id : 0;
        r.seconds = static_cast<int>(std::max<int64_t>(0, size - static_cast<int64_t>(kWavHeader)) / kBytesPerSecond);
        if (!readable) {  // it may have been sent already, so don't do that again without asking
            r.failed = true;
            r.error = "Found on the SD card, but the list of recordings was lost.";
        }
        list.push_back(r);
        changed = true;
    }
    std::sort(list.begin(), list.end(), [](const Recording& a, const Recording& b) { return a.id > b.id; });
    return changed;
}

int Recordings::waiting() const {
    return static_cast<int>(std::count_if(list.begin(), list.end(), [](const Recording& r) { return r.stage != Stage::Saved; }));
}

std::vector<int64_t> Recordings::expired(time_t now) const {
    std::vector<int64_t> out;
    for (const auto& r : list)
        if (r.stage == Stage::Saved && r.when && now > r.when + kKeepSeconds) out.push_back(r.id);
    return out;
}

std::string fileName(const std::string& title, const Recording& r) {
    std::string s;
    for (unsigned char c : title) {
        if (c < ' ' || strchr("\\/:*?\"<>|#^[]", c)) c = ' ';
        if (c != ' ' || (!s.empty() && s.back() != ' ')) s += static_cast<char>(c);
    }
    s = notes::cutUtf8(s, 80);
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    while (!s.empty() && (s.front() == '.' || s.front() == ' ')) s.erase(0, 1);
    if (!s.empty()) return s;
    return "Voice note " + (r.when ? stamp(r, "%Y-%m-%d %H.%M") : std::to_string(r.id));
}

std::string noteText(const Recording& r) {
    return "---\nrecorded: " + (r.when ? stamp(r, "%Y-%m-%dT%H:%M:%S") : "inkpad " + std::to_string(r.id)) + "\n---\n" + r.text + "\n";
}

int process(const Config& c, Cloud& cloud, notes::Api& api, Host& host) {
    int done = 0;
    bool gemini = c.gemini, server = c.server;
    for (Recording r : host.waiting()) {
        if (host.cancelled()) break;
        if (r.failed || r.stage == Stage::Saved || r.forMuse()) continue;  // what is for Muse goes another way
        if (r.stage == Stage::Waiting) {
            if (!gemini) continue;
            if (r.tries >= kMaxTries) {
                r.failed = true;
                r.error = "inkpad stopped several times while transcribing this.";
                host.update(r);
                continue;
            }
            r.tries++;  // stays counted only if inkpad crashes before the answer
            if (!host.update(r)) continue;
            host.working(r.id);
            std::string before, after, reply;
            request(c.model, r.kind, before, after);
            const int http = before.empty() ? 0 : cloud.transcribe(r.id, before, after, reply);
            const bool cut = host.cancelled() && !http;
            Transcript t = readReply(http, reply, r.kind);
            r.tries = 0;
            r.error = cut ? "" : t.error;
            r.failed = t.result == Transcript::Refused || t.result == Transcript::NoSpeech;
            if (t.result == Transcript::Ok) {
                r.stage = Stage::Ready;
                r.title = t.title, r.text = t.text, r.items = t.items;
            }
            host.working(0);
            if (!host.update(r)) continue;
            if (t.result == Transcript::Key || t.result == Transcript::Later) gemini = false;  // the others would fare the same
            if (r.stage != Stage::Ready || host.cancelled()) continue;
        }
        if (!server || r.kind == Kind::Muse) continue;
        const Sent s = r.kind == Kind::Note ? sendNote(c, api, host, r) : sendTodos(c, api, host, r);
        if (s == Sent::Yes) {
            r.stage = Stage::Saved;
            r.error.clear();
            done++;
        } else if (s == Sent::Stop) {
            server = false;
        }
        host.update(r);
    }
    return done;
}
}  // namespace voice
