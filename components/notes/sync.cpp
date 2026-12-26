#include "notes/sync.h"
#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include "cJSON.h"

namespace notes {
namespace {
constexpr int kPage = 100, kMaxNotes = 5000, kNotFound = 430, kNoMatch = 442, kNoVault = 420;
constexpr const char* kOffline = "Couldn't reach your notes server.";
constexpr const char* kCard = "Couldn't write to the SD card.";

struct Free {
    void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, Free>;
const cJSON* get(const cJSON* j, const char* key) { return cJSON_GetObjectItemCaseSensitive(j, key); }
bool text(const cJSON* j, const char* key, std::string& out) {
    const cJSON* v = get(j, key);
    if (!cJSON_IsString(v)) return false;
    out = v->valuestring;
    return true;
}
int64_t number(const cJSON* j, const char* key) {
    const cJSON* v = get(j, key);
    return cJSON_IsNumber(v) ? static_cast<int64_t>(v->valuedouble) : 0;
}

struct Answer {
    Json root;
    const cJSON* data = nullptr;
    int code = 0;  // the server's own number; it always uses HTTP 200
    bool ok = false;
    std::string error;
};

std::string explain(int http, int code) {
    switch (code) {
        case 306: case 307: case 308: case 309: return "The notes server didn't accept the token. Check it in Setup.";
        case 310: return "The notes token has expired. Make a new one and add it in Setup.";
        case 312: case 313: case 314: case 315: return "The notes token isn't allowed to do this. Check its permissions.";
        case kNoVault: return "The notes server has no vault with that name. Check it in Setup.";
        case 303: return "The notes server is busy. Try again later.";
        default: break;
    }
    if (http == 401 || http == 403) return "The notes server refused the connection (code " + std::to_string(http) + ").";
    if (!http) return kOffline;
    return "The notes server had a problem (code " + std::to_string(code ? code : http) + ").";
}

Answer ask(Api& api, const std::string& path, const std::string& body = "") {
    Answer a;
    std::string reply;
    const int http = api.call(path, body, reply);
    if (http) a.root.reset(cJSON_ParseWithLength(reply.data(), reply.size()));
    a.code = static_cast<int>(number(a.root.get(), "code"));
    a.data = get(a.root.get(), "data");
    a.ok = http == 200 && cJSON_IsTrue(get(a.root.get(), "status"));
    if (!a.ok) a.error = explain(http, a.code);
    return a;
}

std::string where(const Config& c, const std::string& path) { return "vault=" + urlEscape(c.vault) + "&path=" + urlEscape(path); }

std::string replaceBody(const Config& c, const std::string& find, const std::string& with) {
    const Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "vault", c.vault.c_str());
    cJSON_AddStringToObject(j.get(), "path", c.todoPath.c_str());
    cJSON_AddStringToObject(j.get(), "find", find.c_str());
    cJSON_AddStringToObject(j.get(), "replace", with.c_str());
    cJSON_AddBoolToObject(j.get(), "failIfNoMatch", true);
    char* p = cJSON_PrintUnformatted(j.get());
    std::string s = p ? p : "";
    cJSON_free(p);
    return s;
}

// Sends the waiting ticks and brings back the todo file.
bool todos(const Config& c, Api& api, Host& host, SyncResult& r) {
    const std::string path = "/api/note?" + where(c, c.todoPath);
    Answer a = ask(api, path);
    if (a.code == kNotFound) {
        r.notice = "Your todo file wasn't found. Check its name in Setup.";
        return true;
    }
    std::string content;
    if (!a.ok || !text(a.data, "content", content)) {
        r.error = a.ok ? explain(200, 0) : a.error;
        return false;
    }
    int lost = 0;
    for (const Edit& e : host.edits()) {
        if (host.cancelled()) return false;
        std::string find, with;
        Match m = prepare(content, e, find, with);
        if (m == Match::Ready) {
            const std::string body = replaceBody(c, find, with);
            if (body.empty()) {
                r.error = "Not enough memory.";
                return false;
            }
            a = ask(api, "/api/note/replace", body);
            if (a.code == kNoMatch) m = Match::Gone;  // edited in the last moment
            else if (!a.ok || !text(get(a.data, "note"), "content", content)) {
                r.error = a.ok ? explain(200, 0) : a.error;
                return false;  // stays waiting. If it did arrive, the next sync notices.
            }
        }
        const bool sent = m == Match::Ready || m == Match::AlreadyDone;
        lost += !sent;
        if (!(sent ? host.accepted(e, content) : host.rejected(e))) {
            r.error = kCard;
            return false;
        }
    }
    if (lost) r.notice = lost == 1 ? "One tick wasn't saved, because that todo has changed." : std::to_string(lost) + " ticks weren't saved, because those todos have changed.";
    if (!host.todoContent(content)) {
        r.error = kCard;
        return false;
    }
    return true;
}

struct Listed {
    Note note;
    size_t size;
};

// `complete` tells whether every note was surely seen, so that missing ones can be deleted here.
bool list(const Config& c, Api& api, Host& host, std::vector<Listed>& out, bool& complete, SyncResult& r) {
    std::set<int64_t> seen;
    int total = 0;
    bool steady = true;
    for (int page = 1; page == 1 || (page - 1) * kPage < total; page++) {
        if (host.cancelled()) return false;
        // By creation time, so that a note edited meanwhile doesn't move to another page.
        const Answer a = ask(api, "/api/notes?vault=" + urlEscape(c.vault) + "&sortBy=ctime&sortOrder=asc&pageSize=" + std::to_string(kPage) + "&page=" + std::to_string(page));
        const cJSON* pager = get(a.data, "pager");
        if (!a.ok || !cJSON_IsNumber(get(pager, "totalRows"))) {
            r.error = a.ok ? explain(200, 0) : a.error;
            return false;
        }
        const int now = static_cast<int>(number(pager, "totalRows"));
        if (page > 1 && now != total) steady = false;
        total = now;
        if (total > kMaxNotes) {
            r.error = "This vault has more than " + std::to_string(kMaxNotes) + " notes, too many for inkpad.";
            return false;
        }
        const cJSON* e;
        cJSON_ArrayForEach(e, get(a.data, "list")) {
            Listed l;
            l.note.id = number(e, "id");
            if (l.note.id <= 0 || !text(e, "path", l.note.path) || !seen.insert(l.note.id).second) continue;
            l.note.changed = number(e, "mtime");
            l.note.stamp = number(e, "lastTime");
            l.note.version = number(e, "version");
            l.size = static_cast<size_t>(std::max<int64_t>(0, number(e, "size")));
            if (isMarkdown(l.note.path) && inFolders(l.note.path, c.folders)) out.push_back(std::move(l));
        }
    }
    complete = steady && static_cast<int>(seen.size()) == total;
    return true;
}
}  // namespace

std::string noteFile(int64_t id) { return std::to_string(id) + ".md"; }

std::string urlEscape(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
        else {
            out += '%';
            out += "0123456789ABCDEF"[c >> 4];
            out += "0123456789ABCDEF"[c & 15];
        }
    }
    return out;
}

SyncResult sync(const Config& c, Api& api, Files& files, Host& host, Library& library) {
    SyncResult r;
    if (!c.todoPath.empty() && !todos(c, api, host, r)) return r;
    std::vector<Listed> listed;
    bool complete = false;
    if (host.cancelled() || !list(c, api, host, listed, complete, r)) return r;

    std::map<int64_t, Note> have;
    for (auto& n : library.notes) have[n.id] = n;
    std::vector<Listed> wanted;
    std::set<int64_t> there;
    Library next;
    for (const auto& l : listed) {
        there.insert(l.note.id);
        const auto old = have.find(l.note.id);
        if (old != have.end() && old->second.stamp == l.note.stamp && old->second.version == l.note.version) {
            Note n = l.note;
            n.excerpt = old->second.excerpt;
            next.notes.push_back(std::move(n));
        } else {
            wanted.push_back(l);
            if (old != have.end()) next.notes.push_back(old->second);  // the old copy, until the new one is here
        }
    }
    std::vector<int64_t> gone;
    for (const auto& [id, n] : have)
        if (!there.count(id)) {
            // Outside the chosen folders it goes at once; otherwise only if the list was surely complete.
            if (complete || !inFolders(n.path, c.folders)) gone.push_back(id);
            else next.notes.push_back(n);
        }
    std::sort(wanted.begin(), wanted.end(), [](const Listed& a, const Listed& b) { return a.note.changed > b.note.changed; });

    const auto save = [&] {
        next.sort();
        library = next;
        if (!files.write(kIndexFile, library.pack())) return false;
        host.publish(library);
        return true;
    };
    for (size_t i = 0; i < wanted.size(); i++) {
        host.progress(static_cast<int>(i), static_cast<int>(wanted.size()));
        if (host.cancelled()) break;
        Note n = wanted[i].note;
        std::string content;
        if (wanted[i].size > kMaxNote) {
            content = "This note is too large for inkpad.";
        } else {
            const Answer a = ask(api, "/api/note?" + where(c, n.path));
            if (a.code == kNotFound) continue;  // deleted or renamed just now; the next sync sorts it out
            if (!a.ok || !text(a.data, "content", content)) {
                r.error = a.ok ? explain(200, 0) : a.error;
                break;
            }
            // It may have been edited since it was listed. This is the version we hold.
            n.changed = number(a.data, "mtime");
            n.stamp = number(a.data, "lastTime");
            n.version = number(a.data, "version");
        }
        if (!files.write(noteFile(n.id), content)) {
            r.error = kCard;
            break;
        }
        n.excerpt = excerptOf(content);
        std::erase_if(next.notes, [&](const Note& o) { return o.id == n.id; });
        next.notes.push_back(std::move(n));
        r.fetched++;
        if (r.fetched % 25 == 0 && !save()) {  // a long first sync can be used, and stopped, along the way
            r.error = kCard;
            break;
        }
    }
    // The index first: a leftover file is harmless, a missing one isn't.
    if (!save() && r.error.empty()) r.error = kCard;
    else
        for (int64_t id : gone) {
            files.remove(noteFile(id));
            r.removed++;
        }
    return r;
}
}  // namespace notes
