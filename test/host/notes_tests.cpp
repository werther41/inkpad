// The notes, todos and sync, against a stand-in for the Fast Note Sync server.
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include "cJSON.h"
#include "check.h"
#include "core/reader.h"
#include "core/app.h"
#include "core/text.h"
#include "notes/server.h"
#include "notes/sync.h"
#include "voice/wav.h"

using namespace notes;

std::string sampleEpub();
std::unique_ptr<books::Source> memorySource(const std::string& s);

namespace {
void testText() {
    CHECK(plain("**Bold** and *it*, `a*b*`, ~~no~~ [site](http://x.y/z) [[Notes/Plan|the plan]] ![[pic.png]]") ==
          "Bold and it, a*b*, no site the plan [pic.png]");
    CHECK(plain("snake_case_name 2 * 3 * 4 [ ] \\*kept\\* **open") == "snake_case_name 2 * 3 * 4 [ ] *kept* **open");
    CHECK(plain("[[Plan]] ![](a.png) ==hot==") == "Plan [image] hot");
    CHECK(excerptOf("---\ntags: a\n---\n# Title\n\n- [ ] **Buy** milk\n") == "Buy milk");
    CHECK(excerptOf("---\nnever closed\n") == "never closed" || !excerptOf("---\nnever closed\n").empty());
    CHECK(titleOf("A/B/C d.md") == "C d" && folderOf("A/B/C d.md") == "A/B" && folderOf("x.md").empty() && titleOf("x.MD") == "x");
    CHECK(splitFolders(" Inbox/, /Projects/Big ,,") == (std::vector<std::string>{"Inbox", "Projects/Big"}));
    CHECK(inFolders("Inbox/a.md", {"Inbox"}) && !inFolders("Inbox2/a.md", {"Inbox"}) && inFolders("x.md", {}));
    CHECK(cutUtf8("aé", 2) == "a" && notes::urlEscape("a b/é") == "a%20b%2F%C3%A9");
    std::mt19937 rng(7);
    for (int i = 0; i < 20000; i++) {  // nothing a note contains may break these
        std::string s;
        for (int n = rng() % 60; n > 0; n--) s += "[]()*_`~!|#->x \n\t\\=1.é"[rng() % 24];
        plain(s), excerptOf(s), parseTodos(s);
        if (i % 20 == 0) CHECK(!layoutNote(1, "a/b.md", "", s, rng() % 4)->pages.empty());
    }
}

void testLibrary() {
    Library l;
    l.notes = {{5, "B/x.md", 10, 1, 1, "one\ttwo"}, {6, "a/y.md", 30, 2, 3, ""}, {7, "top.md", 20, 2, 3, "é"}};
    l.sort();
    CHECK(l.notes[0].id == 6 && l.notes[2].id == 5 && l.find(7) && !l.find(8));
    const auto f = l.folders();
    CHECK(f.size() == 3 && f[0].path.empty() && f[1].path == "a" && f[2].path == "B");
    Library m;
    const std::string s = l.pack();
    CHECK(Library::unpack(s, m) && m.notes.size() == 3 && m.notes[2].excerpt == "one two" && m.notes[0].changed == 30);
    for (size_t cut = 0; cut < s.size(); cut++) CHECK(!Library::unpack(s.substr(0, cut), m));
    CHECK(Library::unpack(Library{}.pack(), m) && m.notes.empty());
}

void testTodo() {
    const std::string s = "---\na: b\n---\n# Home\n- [ ] Reply\r\n- [x] Buy milk\n\t* [ ] **Call** Sam\n```\n- [ ] code\n```\n## Work\n1. [ ] Plan\n- [-] Dropped\n- [ ] Reply\n- [ ]\n- plain";
    const auto t = parseTodos(s);
    CHECK(t.size() == 6 && t[0].heading == "Home" && t[0].line == "- [ ] Reply" && t[0].twice && t[1].done && !t[1].twice);
    CHECK(t[2].indent == 2 && t[2].text == "Call Sam" && t[3].heading == "Work" && t[3].text == "Plan" && t[4].done && t[5].twice);
    CHECK(toggled("- [ ] a") == "- [x] a" && toggled("- [X] a") == "- [ ] a" && toggled("- [-] a").empty() && toggled("text").empty());

    TodoFile f;
    f.base = s;
    CHECK(!f.toggle("- [ ] Reply") && f.toggle("1. [ ] Plan") && f.edits.size() == 1 && f.shown().find("1. [x] Plan") != std::string::npos);
    TodoFile g;
    g.base = s;
    g.unpackEdits(f.packEdits());
    CHECK(g.edits == f.edits);
    g.unpackEdits("junk\nmore\nhalf");
    CHECK(g.edits.empty());
    CHECK(f.toggle("1. [x] Plan") && f.edits.size() == 1 && f.shown() == s);
    f.edits.clear();
    // Changed their mind while the tick was being sent.
    f.toggle("1. [ ] Plan");
    const Edit sent = f.edits[0];
    f.toggle("1. [x] Plan");
    std::string after = s;
    after.replace(after.find("1. [ ]"), 6, "1. [x]");
    f.accepted(sent, after);
    CHECK(f.edits.size() == 1 && f.edits[0].from == "1. [x] Plan" && f.shown() == s);

    std::string find, with;
    const std::string near = "- [ ] Buy milk and eggs\n- [ ] Buy milk\n  - [ ] Buy milk\n";
    CHECK(prepare(near, {"- [ ] Buy milk", "- [x] Buy milk"}, find, with) == Match::Ready);
    std::string r = near;
    r.replace(r.find(find), find.size(), with);
    CHECK(r == "- [ ] Buy milk and eggs\n- [x] Buy milk\n  - [ ] Buy milk\n");
    const std::string first = "- [ ] a\nx\n  - [ ] a\ny\n";  // the first line has no line ending before it
    CHECK(prepare(first, {"- [ ] a", "- [x] a"}, find, with) == Match::Ready);
    CHECK(find.find("x") != std::string::npos && with.compare(0, 7, "- [x] a") == 0);
    CHECK(parseTodos("[ ] a\n[x] b\n[a](b)\n[[x]] y\n").empty());  // not tasks in Obsidian either
    CHECK(prepare("- [x] a", {"- [ ] a", "- [x] a"}, find, with) == Match::AlreadyDone);
    CHECK(prepare("- [ ] a\n- [ ] a", {"- [ ] a", "- [x] a"}, find, with) == Match::Twice);
    CHECK(prepare("", {"- [ ] a", "- [x] a"}, find, with) == Match::Gone);
}

struct Server : Api {
    struct N {
        int64_t id;
        std::string content;
        int64_t mtime, last, version;
    };
    std::map<std::string, N> notes;
    int64_t clock = 1000, ids = 0;
    int calls = 0, failAt = -1, loseReplyAt = -1, gets = 0, replaces = 0, forceCode = 0;
    std::function<void(int)> before;  // someone else editing meanwhile
    void put(const std::string& p, const std::string& c) {
        auto& n = notes[p];
        if (!n.id) n.id = ++ids;
        n.content = c;
        n.mtime = n.last = ++clock;
        n.version++;
    }
    static std::string param(const std::string& url, const std::string& key) {
        size_t at = url.find(key + "=");
        while (at != std::string::npos && at && url[at - 1] != '?' && url[at - 1] != '&') at = url.find(key + "=", at + 1);
        if (at == std::string::npos) return "";
        const std::string v = url.substr(at + key.size() + 1, url.find('&', at) - at - key.size() - 1);
        std::string out;
        for (size_t i = 0; i < v.size(); i++) {
            if (v[i] == '%') out += static_cast<char>(strtol(v.substr(i + 1, 2).c_str(), nullptr, 16)), i += 2;
            else out += v[i];
        }
        return out;
    }
    static cJSON* describe(const std::string& p, const N& n, bool full) {
        cJSON* j = cJSON_CreateObject();
        if (!full) cJSON_AddNumberToObject(j, "id", n.id), cJSON_AddNumberToObject(j, "size", n.content.size());
        cJSON_AddStringToObject(j, "path", p.c_str());
        cJSON_AddNumberToObject(j, "mtime", n.mtime);
        cJSON_AddNumberToObject(j, "lastTime", n.last);
        cJSON_AddNumberToObject(j, "version", n.version);
        if (full) cJSON_AddStringToObject(j, "content", n.content.c_str());
        return j;
    }
    int answer(std::string& reply, int code, cJSON* data) {
        cJSON* j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "code", code);
        cJSON_AddBoolToObject(j, "status", code == 1);
        if (data) cJSON_AddItemToObject(j, "data", data);
        char* p = cJSON_PrintUnformatted(j);
        reply = p;
        cJSON_free(p);
        cJSON_Delete(j);
        return 200;
    }
    int call(const std::string& path, const std::string& body, std::string& reply) override {
        const int n = calls++;
        if (before) before(n);
        if (n == failAt) return 0;
        const int http = handle(path, body, reply);
        if (n == loseReplyAt) return reply.clear(), 0;
        return http;
    }
    int handle(const std::string& path, const std::string& body, std::string& reply) {
        if (forceCode) return answer(reply, forceCode, nullptr);
        if (path.compare(0, 11, "/api/notes?") == 0) {
            CHECK(param(path, "vault") == "My vault" && param(path, "sortBy") == "ctime" && param(path, "sortOrder") == "asc");
            const int page = atoi(param(path, "page").c_str()), size = atoi(param(path, "pageSize").c_str());
            std::vector<std::pair<std::string, N>> all(notes.begin(), notes.end());
            std::sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.second.id < b.second.id; });
            cJSON* data = cJSON_CreateObject();
            cJSON* list = cJSON_AddArrayToObject(data, "list");
            for (size_t i = (page - 1) * size; i < all.size() && i < static_cast<size_t>(page * size); i++)
                cJSON_AddItemToArray(list, describe(all[i].first, all[i].second, false));
            cJSON_AddNumberToObject(cJSON_AddObjectToObject(data, "pager"), "totalRows", all.size());
            return answer(reply, 1, data);
        }
        if (path.compare(0, 10, "/api/note?") == 0) {
            gets++;
            const auto it = notes.find(param(path, "path"));
            return it == notes.end() ? answer(reply, 430, nullptr) : answer(reply, 1, describe(it->first, it->second, true));
        }
        if (path == "/api/note" || path == "/api/note/append") {
            const Json j(cJSON_Parse(body.c_str()));
            std::string p, c;
            CHECK(text(j.get(), "path", p) && text(j.get(), "content", c));
            const bool append = path != "/api/note";
            if (append && !notes.count(p)) return answer(reply, 430, nullptr);
            if (!append && notes.count(p)) return answer(reply, 440, nullptr);
            CHECK(append || cJSON_IsTrue(get(j.get(), "createOnly")));  // an existing note is never replaced
            put(p, (append ? notes[p].content : "") + c);
            return answer(reply, 1, describe(p, notes[p], true));
        }
        CHECK(path == "/api/note/replace");
        replaces++;
        cJSON* j = cJSON_Parse(body.c_str());
        const std::string p = cJSON_GetObjectItem(j, "path")->valuestring, find = cJSON_GetObjectItem(j, "find")->valuestring,
                          with = cJSON_GetObjectItem(j, "replace")->valuestring;
        CHECK(cJSON_IsTrue(cJSON_GetObjectItem(j, "failIfNoMatch")) && !cJSON_GetObjectItem(j, "regex") && !cJSON_GetObjectItem(j, "all"));
        cJSON_Delete(j);
        auto& note = notes.at(p);
        const size_t at = note.content.find(find);
        if (at == std::string::npos) return answer(reply, 442, nullptr);
        std::string c = note.content;
        put(p, c.replace(at, find.size(), with));
        cJSON* data = cJSON_CreateObject();
        cJSON_AddItemToObject(data, "note", describe(p, notes.at(p), true));
        return answer(reply, 1, data);
    }
};

struct Card : Files {
    std::map<std::string, std::string> files;
    int failAt = -1, writes = 0;
    bool read(const std::string& n, std::string& out) override { return files.count(n) ? out = files[n], true : false; }
    bool write(const std::string& n, const std::string& d) override { return writes++ == failAt ? false : (files[n] = d, true); }
    void remove(const std::string& n) override { files.erase(n); }
};

struct Phone : Host {
    TodoFile todo;
    int stopAfter = -1, asked = 0, published = 0;
    bool cancelled() override { return stopAfter >= 0 && asked++ >= stopAfter; }
    void progress(int, int) override {}
    void publish(const Library&) override { published++; }
    std::vector<Edit> edits() override { return todo.edits; }
    bool accepted(const Edit& e, const std::string& c) override { return todo.accepted(e, c), true; }
    bool rejected(const Edit& e) override { return todo.rejected(e), true; }
    bool todoContent(const std::string& c) override { return todo.base = c, true; }
};

bool same(const Server& s, const Library& l, const Card& c, const std::vector<std::string>& folders) {
    size_t wanted = 0;
    for (const auto& [p, n] : s.notes) {
        if (!inFolders(p, folders)) continue;
        wanted++;
        const Note* mine = l.find(n.id);
        if (!mine || mine->path != p || mine->stamp != n.last || c.files.at(noteFile(n.id)) != n.content) return false;
    }
    Library stored;
    return wanted == l.notes.size() && c.files.size() == wanted + 1 && Library::unpack(c.files.at(kIndexFile), stored) && stored.notes.size() == wanted;
}

void testSync() {
    const Config cfg{"My vault", "Lists/Todo é.md", {"Inbox", "Projects"}};
    Server s;
    Card card;
    Phone phone;
    Library lib;
    s.put(cfg.todoPath, "- [ ] a\n- [ ] b\n");
    for (int i = 0; i < 230; i++) s.put((i % 3 ? "Inbox/n" : "Other/n") + std::to_string(i) + ".md", "text " + std::to_string(i));
    SyncResult r = sync(cfg, s, card, phone, lib);
    CHECK(r.error.empty() && r.fetched == 153 && same(s, lib, card, cfg.folders) && phone.published > 3 && phone.todo.base == "- [ ] a\n- [ ] b\n");
    s.gets = 0;
    CHECK(sync(cfg, s, card, phone, lib).error.empty() && s.gets == 1);  // nothing new: only the todo file is read

    // A tick, an edit elsewhere, a deletion.
    phone.todo.toggle("- [ ] b");
    s.put("Inbox/n1.md", "changed");
    s.notes.erase("Inbox/n2.md");
    r = sync(cfg, s, card, phone, lib);
    CHECK(r.error.empty() && r.fetched == 1 && r.removed == 1 && same(s, lib, card, cfg.folders));
    CHECK(s.notes[cfg.todoPath].content == "- [ ] a\n- [x] b\n" && phone.todo.edits.empty());

    // The reply to a tick is lost: it isn't sent twice, and isn't reported as a problem.
    phone.todo.toggle("- [ ] a");
    s.loseReplyAt = s.calls + 1;
    s.replaces = 0;
    CHECK(!sync(cfg, s, card, phone, lib).error.empty() && phone.todo.edits.size() == 1);
    r = sync(cfg, s, card, phone, lib);
    CHECK(r.error.empty() && r.notice.empty() && s.replaces == 1 && phone.todo.edits.empty() && s.notes[cfg.todoPath].content == "- [x] a\n- [x] b\n");

    // The todo was reworded meanwhile: nothing is overwritten, and the person is told.
    phone.todo.toggle("- [x] a");
    s.put(cfg.todoPath, "- [x] a, reworded\n");
    r = sync(cfg, s, card, phone, lib);
    CHECK(r.error.empty() && !r.notice.empty() && phone.todo.edits.empty() && s.notes[cfg.todoPath].content == "- [x] a, reworded\n");

    // Changing the folders brings in and removes the right ones.
    Config other = cfg;
    other.folders = {"Other"};
    CHECK(sync(other, s, card, phone, lib).error.empty() && same(s, lib, card, other.folders));
    other.folders.clear();
    CHECK(sync(other, s, card, phone, lib).error.empty() && same(s, lib, card, {}));

    // Too large, missing todo file, refusals.
    s.put("Inbox/huge.md", std::string(kMaxNote + 1, 'x'));
    CHECK(sync(cfg, s, card, phone, lib).error.empty() && card.files.at(noteFile(s.notes["Inbox/huge.md"].id)).size() < 100);
    s.notes.erase("Inbox/huge.md");
    s.notes.erase(cfg.todoPath);
    r = sync(cfg, s, card, phone, lib);
    CHECK(r.error.empty() && r.notice.find("todo file") != std::string::npos);
    const size_t before = lib.notes.size();
    for (int code : {308, 310, 315, 420, 301}) {
        s.forceCode = code;
        CHECK(!sync(cfg, s, card, phone, lib).error.empty() && lib.notes.size() == before);
    }
    s.forceCode = 0;
}

// Random edits on both sides, lost connections, a full card and stops in the middle. After a quiet sync
// both sides must agree, and no edit made elsewhere may ever be lost.
void testSyncRandomly() {
    for (int seed = 0; seed < 150; seed++) {
        std::mt19937 rng(seed);
        const Config cfg{"My vault", "Todo.md", {}};
        Server s;
        Card card;
        Phone phone;
        Library lib;
        std::string start;
        for (int i = 0; i < 12; i++) start += "- [ ] item " + std::to_string(i) + (i % 4 ? "\n" : "\r\n");
        s.put(cfg.todoPath, start);
        std::map<std::string, bool> want;  // the last word on each item, wherever it came from
        int added = 100;
        const auto elsewhere = [&] {
            const int k = rng() % 4;
            if (k == 0) s.put("n" + std::to_string(rng() % 250) + ".md", "v" + std::to_string(rng()));
            if (k == 1 && s.notes.size() > 3) {
                auto it = std::next(s.notes.begin(), rng() % s.notes.size());
                if (it->first != cfg.todoPath) s.notes.erase(it);
            }
            if (k == 2) s.put(cfg.todoPath, "- [ ] item " + std::to_string(added++) + "\n" + s.notes[cfg.todoPath].content);
            if (k == 3) s.put(cfg.todoPath, s.notes[cfg.todoPath].content + "- [ ] item " + std::to_string(added++) + "\n");
        };
        const auto tick = [&] {
            const auto t = parseTodos(phone.todo.shown());
            if (t.empty()) return;
            const auto& pick = t[rng() % t.size()];
            CHECK(phone.todo.toggle(pick.line));
            want[pick.text] = !pick.done;
        };
        for (int i = 0; i < 120; i++) s.put("n" + std::to_string(i) + ".md", "first");
        for (int round = 0; round < 12; round++) {
            for (int i = rng() % 4; i > 0; i--) elsewhere();
            for (int i = rng() % 4; i > 0; i--) tick();
            s.before = [&](int) {
                if (rng() % 6 == 0) elsewhere();
                if (rng() % 6 == 0) tick();
            };
            s.failAt = rng() % 3 ? -1 : s.calls + rng() % 6;
            s.loseReplyAt = rng() % 3 ? -1 : s.calls + rng() % 6;
            card.failAt = rng() % 4 ? -1 : card.writes + rng() % 6;
            phone.asked = 0;
            phone.stopAfter = rng() % 4 ? -1 : rng() % 10;
            sync(cfg, s, card, phone, lib);
            for (const auto& n : lib.notes) CHECK(card.files.count(noteFile(n.id)));  // every listed note can be opened
            if (rng() % 4 == 0 && card.files.count(kIndexFile)) CHECK(Library::unpack(card.files[kIndexFile], lib));  // switched off
        }
        s.before = nullptr;
        s.failAt = s.loseReplyAt = card.failAt = phone.stopAfter = -1;
        for (int i = 0; i < 2; i++) CHECK(sync(cfg, s, card, phone, lib).error.empty());
        for (auto it = card.files.begin(); it != card.files.end();)  // leftovers from a stop are allowed
            it = it->first != kIndexFile && !lib.find(atoll(it->first.c_str())) ? card.files.erase(it) : std::next(it);
        CHECK(same(s, lib, card, {}) && phone.todo.edits.empty() && phone.todo.base == s.notes[cfg.todoPath].content);
        const auto t = parseTodos(s.notes[cfg.todoPath].content);
        CHECK(t.size() == static_cast<size_t>(12 + added - 100));
        for (const auto& [text, done] : want)
            CHECK(std::count_if(t.begin(), t.end(), [&](const Todo& x) { return x.text == text && x.done == done; }) == 1);
    }
}

void testLayout() {
    std::string s = "---\nx: 1\n---\nIntro text.\n\n## Part\n- one\n- [x] two\n  1. three\n> quoted\n\n| a | b |\n|---|---|\n| 1 | 2 |\n\n---\n```\ncode  here\n```\n";
    for (int i = 0; i < 200; i++) s += "Paragraph " + std::to_string(i) + " with enough words in it to need more than one line on this screen.\n\n";
    s += std::string(200000, 'w');  // no spaces at all
    for (int size = 0; size < 4; size++) {
        const auto d = layoutNote(3, "P/A long title that needs several lines to be shown in full.md", "Changed today", s, size);
        CHECK(d->id == 3 && d->folder == "P" && d->pages.size() > 20);
        size_t marks = 0;
        for (int p = 0; p < d->count(); p++) {
            const uint32_t end = p + 1 < d->count() ? d->pages[p + 1] : d->lines.size();
            CHECK(end > d->pages[p]);
            int last = 0;
            for (uint32_t i = d->pages[p]; i < end; i++) {
                const DocLine& l = d->lines[i];
                CHECK(l.y > last && l.y < kHeight - 50 && l.x + textWidth(std::string(d->line(l)), *l.font) <= kWidth - 20);
                last = l.y;
                marks += l.mark != DocLine::None;
            }
        }
        CHECK(marks == 3);
    }
    CHECK(layoutNote(1, "a.md", "", "", 1)->pages.size() == 1);
}
}  // namespace

// Presses random buttons for a long time, with the content changing underneath, and draws every screen.
static int64_t i64(int v) { return v; }
static void testRandomButtons(int seed) {
    std::mt19937 rng(seed);
    App a;
    Model m;
    std::vector<uint8_t> frame(kFrameBytes);
    int seen[32] = {}, opened = 0, ticked = 0, kept = 0, deleted = 0, read = 0, moved = 0;
    const std::string epub = sampleEpub();
    Reader reader([&](const std::string& path) -> std::unique_ptr<books::Source> {
        if (path == "gone.epub") return nullptr;
        return memorySource(path == "bad.epub" ? "nonsense" : path == "text.md" ? "# T\n## A\n" + std::string(9000, 'x') + "\n## B\nend" : epub);
    });
    std::vector<App::BookRequest> requests;
    const auto follow = [&](Action act) {
        if (act == Action::OpenBook) {
            read++;
            CHECK(m.shelf && a.bookRequest().id);
            requests.push_back(a.bookRequest());
        }
        if (act == Action::BookMoved) {
            moved++;
            const auto p = a.bookPlace();
            CHECK(p.id && p.section >= 0 && p.percent >= 0 && p.percent <= 100 && p.offset != kEnd);
            auto s = std::make_shared<books::Shelf>(*m.shelf);
            if (auto* e = s->find(p.id)) e->section = p.section, e->offset = p.offset, e->percent = p.percent, e->opened = i64(moved);
            s->sort();
            m.shelf = s;
        }
    };
    TodoFile todo;
    std::string filler;
    while (filler.size() < 4000) filler += "Some words of an answer. ";
    for (int i = 0; i < 40000; i++) {
        if (rng() % 40 == 0) {
            auto l = std::make_shared<Library>();
            for (int n = rng() % 60; n > 0; n--)
                l->notes.push_back({static_cast<int64_t>(rng() % 80 + 1), (rng() % 5 ? "Folder " + std::to_string(rng() % 14) + "/" : "") + "Note " + std::to_string(n) + ".md",
                                    static_cast<int64_t>(1700000000000 + rng()), 1, 1, "Something"});
            l->sort();
            m.library = rng() % 10 ? l : nullptr;
            todo = {};
            for (int n = rng() % 40; n > 0; n--) todo.base += (rng() % 8 ? "" : "## Heading\n") + std::string(rng() % 3 ? "- [ ] " : "- [x] ") + "thing " + std::to_string(rng() % 60) + "\n";
        }
        if (rng() % 20 == 0) {
            m.sync.state = static_cast<Sync>(rng() % 5);
            m.sync.error = "Couldn't reach your notes server.";
            m.wifi = static_cast<Wifi>(rng() % 5);
            m.portal = static_cast<Portal>(rng() % 6 ? 0 : rng() % 4);
            m.muse.phase = static_cast<MusePhase>(rng() % 12), m.muse.waiting = rng() % 4 == 0, m.muse.failed = rng() % 2;
            if (rng() % 5 == 0) m.muse.talk.clear();
            if (m.muse.talk.empty()) for (int n = rng() % 5, k = 1; k <= n; k++) m.muse.talk.push_back(layoutTalk(k * 3 + rng() % 3, rng() % 4 ? "Why?" : "", rng() % 3 ? filler.substr(0, rng() % filler.size()) : "", rng() % 3 ? "" : "It failed.", m.textSize));
            m.soak.running = rng() % 10 == 0;
            m.now = 1700000000 + rng();
            m.gemini = rng() % 3, m.beeps = rng() % 2, m.wifiOn = rng() % 3;
            auto rs = std::make_shared<voice::Recordings>();
            for (int n = rng() % 12; n > 0; n--) {
                voice::Recording r;
                r.id = n * 1000 + rng() % 3;
                r.when = rng() % 4 ? 1700000000 + rng() : 0;
                r.seconds = rng() % 300;
                r.kind = static_cast<voice::Kind>(rng() % 3);
                r.stage = static_cast<voice::Stage>(rng() % 3);
                r.failed = r.stage != voice::Stage::Saved && rng() % 3 == 0;
                if (r.failed) r.error = "Something went wrong.";
                if (r.stage != voice::Stage::Waiting) {
                    if (r.kind != voice::Kind::Todo) r.title = "Title", r.text = std::string(rng() % 900, 'a') + "\n\nb c";
                    else r.items.assign(1 + rng() % 30, "Call Sam");
                }
                if (m.library && !m.library->notes.empty()) r.path = m.library->notes[0].path;
                rs->list.push_back(r);
            }
            m.recordings = rng() % 10 ? rs : nullptr;
            m.transcribing = rng() % 3 ? 0 : 1000;
            m.playing = rng() % 5 ? 0 : 1000;
        }
        if (rng() % 60 == 0 || !m.shelf) {
            auto s = m.shelf ? std::make_shared<books::Shelf>(*m.shelf) : std::make_shared<books::Shelf>();
            std::vector<std::pair<std::string, int64_t>> files;
            for (const char* n : {"a.epub", "b.epub", "text.md", "bad.epub", "gone.epub", "c.epub", "d.epub", "e.epub", "f.epub", "g.epub"})
                if (rng() % 4) files.push_back({n, 5});
            s->adopt(files);
            m.shelf = s;
            m.lookingForBooks = rng() % 2;
            m.adding.phase = static_cast<Adding::Phase>(rng() % 4), m.adding.code = "123456", m.adding.web.newest = rng() % 2 ? books::idOf("a.epub") : 0;
            m.address = "192.168.1.123";
        }
        if (!requests.empty() && rng() % 3) {  // the answers come later, one by one
            const auto r = requests.front();
            requests.erase(requests.begin());
            const auto* e = m.shelf->find(r.id);
            m.reading = reader.open(r, e ? e->path : "gone.epub", m.textSize);
            if (rng() % 2) reader.prepare();
        }
        m.up += rng() % 4000;
        if (m.rec.busy() && rng() % 3 == 0) m.rec.phase = rng() % 4 ? RecorderState::Done : RecorderState::Failed, m.rec.id = 1000;
        const Screen was = a.screen();
        const Action ticked1 = a.tick(m);
        follow(ticked1);
        if (ticked1 == Action::KeepRecording) CHECK(was == Screen::Recorded && a.kind() == voice::Kind::Note && a.recordingId() == 1000);
        m.todos = rng() % 200 ? std::make_shared<std::vector<Todo>>(parseTodos(todo.shown())) : nullptr;
        if (a.screen() == Screen::Home && rng() % 60 == 0) a.show(Screen::Tools);  // random presses seldom get that far down
        ButtonEvent e = {static_cast<Button>(rng() % 5), rng() % 4 ? Press::Tap : Press::Hold};
        if ((e.button == Button::Up || e.button == Button::Down) && e.press == Press::Hold) e.press = Press::Repeat;
        const Screen was2 = a.screen();
        const Action act = a.onButton(e, m);
        follow(act);
        if (act == Action::StartAdding) CHECK(a.screen() == Screen::AddBooks);
        // However that screen is left, the page is closed, or everything is on the way to sleep.
        if (was2 == Screen::AddBooks && a.screen() != was2 && a.screen() != Screen::PowerMenu) CHECK(act == Action::StopAdding || act == Action::Sleep);
        if (act == Action::StartRecording || act == Action::StartTalking) {
            if (was2 != Screen::Recording) CHECK((act == Action::StartTalking) == (was2 == Screen::Muse));  // there it tries the same again
            if (act == Action::StartTalking) CHECK(m.muse.paired() && !m.muse.waiting && m.wifiOn);
            CHECK(!m.rec.busy());
            m.rec.phase = RecorderState::Starting;
        }
        if (act == Action::KeepRecording) kept++;
        if (act == Action::DeleteRecording || act == Action::SetKind || act == Action::RetryRecording || act == Action::Play) {
            CHECK(a.recordingId());
            deleted += act == Action::DeleteRecording;
        }
        if (act == Action::OpenNote) {
            opened++;
            CHECK(m.library && m.library->find(a.noteId()));
            m.docFailed = rng() % 6 ? 0 : a.noteId();
            std::string text;
            for (int n = rng() % 60; n > 0; n--) text += "- line of text\n\n";
            if (rng() % 3) m.doc = layoutNote(a.noteId(), m.library->find(a.noteId())->path, "", text, m.textSize);
        }
        if (act == Action::TickTodo) {
            ticked++;
            CHECK(todo.toggle(a.todoLine()));
        }
        if (act == Action::SaveTextSize) m.textSize = a.textSize();
        if (rng() % 50 == 0) {
            const Place p = a.place();
            App woke;
            woke.restore(p);
            if (a.screen() < Screen::AddBooks && a.screen() != Screen::BookMenu && a.screen() != Screen::MuseMenu && a.screen() != Screen::Contents && a.screen() != Screen::TextSizes) CHECK(woke.screen() == a.screen());
            a = woke;
            m.reading = {};
            requests.clear();
        }
        seen[static_cast<int>(a.screen())]++;
        if (i % 4 == 0) {
            Canvas c(frame.data());
            a.render(c, m);
        }
    }
    const int rarest = static_cast<int>(std::min_element(seen, seen + static_cast<int>(Screen::PowerMenu) + 1) - seen);
    printf("least seen: %s, %d times\n", screenName(static_cast<Screen>(rarest)), seen[rarest]);
    CHECK(seen[rarest] > 10);
    printf("random buttons: %d notes opened, %d ticked, %d kept, %d deleted, %d books opened, %d pages turned\n", opened, ticked, kept, deleted, read, moved);
    CHECK(opened > 50 && ticked > 50 && kept > 10 && deleted > 10 && read > 100 && moved > 100);
    // From anywhere, holding the middle button leads home.
    m.rec.phase = RecorderState::Off, m.portal = Portal::Off, m.soak.running = false, m.muse.phase = MusePhase::Off;
    a.tick(m);
    for (int i = 0; i < 6; i++) a.onButton({Button::Middle, Press::Hold}, m);
    CHECK(a.screen() == Screen::Home);
}

void testNotes() {
    testText();
    testLibrary();
    testTodo();
    testSync();
    testLayout();
}
void testSyncRandom() { testSyncRandomly(); }
void testButtonsRandom(int seed) { testRandomButtons(seed); }

// ---- Voice notes ----
namespace {
std::string decode64(const std::string& s) {
    std::string out;
    uint32_t v = 0;
    int bits = 0;
    for (char c : s) {
        if (c == '=') break;
        const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        v = v << 6 | static_cast<uint32_t>(strchr(k, c) - k);
        if ((bits += 6) >= 8) out += static_cast<char>(v >> (bits -= 8));
    }
    return out;
}

std::string geminiSays(const std::string& json) {
    const Json j(cJSON_CreateString(json.c_str()));
    return R"({"status":"completed","steps":[{"type":"thought","content":[{"type":"text","text":"hm"}]},{"type":"model_output","content":[{"type":"text","text":)" + print(j.get()) + "}]}]}";
}

struct Gemini : voice::Cloud {
    std::map<int64_t, std::string> says;  // what is spoken in each recording: "note:…", "todo:a|b" or ""
    int calls = 0, http = 200;
    bool loseReply = false;
    std::string error;
    std::function<void()> during;
    int transcribe(int64_t id, const std::string& before, const std::string& after, std::string& reply) override {
        calls++;
        if (during) during();
        const std::string audio = voice::wavHeader(5) + "\x01\x02\xff\x04\x05";
        std::string data;
        voice::Base64 b;
        for (size_t i = 0; i < audio.size(); i += 7) b.add(reinterpret_cast<const uint8_t*>(audio.data()) + i, std::min<size_t>(7, audio.size() - i), data);
        b.finish(data);
        CHECK(data.size() == voice::Base64::length(audio.size()));
        const Json j(cJSON_Parse((before + data + after).c_str()));
        const cJSON* in = cJSON_GetArrayItem(get(j.get(), "input"), 1);
        std::string sent, mime, model;
        CHECK(text(in, "data", sent) && decode64(sent) == audio && text(in, "mime_type", mime) && mime == "audio/wav");
        CHECK(text(j.get(), "model", model) && model == "some-model" && cJSON_IsFalse(get(j.get(), "store")));
        if (loseReply) return 0;
        if (http != 200) return reply = error, http;
        const std::string s = says[id];
        const bool todo = get(get(get(get(j.get(), "response_format"), "schema"), "properties"), "items");
        const Json out(cJSON_CreateObject());
        cJSON_AddBoolToObject(out.get(), "speech", !s.empty());
        if (todo) {
            cJSON* a = cJSON_AddArrayToObject(out.get(), "items");
            for (size_t from = 0; from < s.size();) {
                const size_t end = std::min(s.find('|', from), s.size());
                cJSON_AddItemToArray(a, cJSON_CreateString(s.substr(from, end - from).c_str()));
                from = end + 1;
            }
        } else {
            cJSON_AddStringToObject(out.get(), "title", s.substr(0, s.find(':')).c_str());
            cJSON_AddStringToObject(out.get(), "text", s.c_str());
        }
        reply = geminiSays(print(out.get()));
        return 200;
    }
};

struct Pocket : voice::Host {
    voice::Recordings all;
    std::string todo;
    std::string disk;  // the list as saved
    bool stop = false, cardFull = false;
    int writes = 0, crashAt = -1;
    bool cancelled() override { return stop; }
    std::vector<voice::Recording> waiting() override {
        std::vector<voice::Recording> out;
        for (auto it = all.list.rbegin(); it != all.list.rend(); ++it)
            if (it->stage != voice::Stage::Saved) out.push_back(*it);
        return out;
    }
    void working(int64_t) override {}
    bool update(const voice::Recording& r) override {
        voice::Recording* mine = all.find(r.id);
        if (!mine || (mine->kind != r.kind)) return false;
        if (cardFull) return false;
        if (writes++ == crashAt) throw 1;  // the power goes
        *mine = r;
        disk = all.pack();
        return true;
    }
    bool todoContent(const std::string& c) override { return todo = c, true; }
};

voice::Recording recording(int64_t id, voice::Kind k) {
    voice::Recording r;
    r.id = r.when = id;
    r.seconds = 9;
    r.kind = k;
    return r;
}
int lines(const std::string& s, const std::string& line) {
    int n = 0;
    for (size_t p = s.find(line); p != std::string::npos; p = s.find(line, p + 1)) n += (!p || s[p - 1] == '\n') && (p + line.size() == s.size() || strchr("\r\n", s[p + line.size()]));
    return n;
}
}  // namespace

void testVoice() {
    using namespace voice;
    CHECK(wavHeader(1000).size() == kWavHeader);
    std::string b64;
    for (size_t n = 0; n < 70; n++) {
        std::string raw(n, 0), out;
        for (auto& c : raw) c = static_cast<char>(n * 37 + (&c - raw.data()) * 101);
        voice::Base64 b;
        for (size_t i = 0; i < n; i += 1 + n % 5) b.add(reinterpret_cast<const uint8_t*>(raw.data()) + i, std::min(1 + n % 5, n - i), out);
        b.finish(out);
        CHECK(out.size() == voice::Base64::length(n) && decode64(out) == raw);
    }
    std::vector<int16_t> tone(5000);
    CHECK(beep(tone.data(), tone.size(), 880, 80) == 1280 && !tone[0] && !tone[1279]);

    // Gemini's answers.
    const auto key = R"([{"error":{"code":400,"message":"nope","status":"INVALID_ARGUMENT","details":[{"reason":"API_KEY_INVALID"}]}}])";
    CHECK(readReply(400, key, Kind::Note).result == Transcript::Key);
    CHECK(readReply(401, R"({"error":{"code":"authentication"}})", Kind::Note).result == Transcript::Key);
    CHECK(readReply(429, R"({"error":{"code":"quota_exceeded"}})", Kind::Note).result == Transcript::Key);
    CHECK(readReply(400, R"({"error":{"code":"safety"}})", Kind::Note).result == Transcript::Refused);
    CHECK(readReply(503, "<html>", Kind::Note).result == Transcript::Later && readReply(0, "", Kind::Note).result == Transcript::Later);
    CHECK(readReply(200, "{\"status\":", Kind::Note).result == Transcript::Later);
    CHECK(readReply(200, R"({"status":"incomplete","steps":[]})", Kind::Note).result == Transcript::Refused);
    CHECK(readReply(200, geminiSays("not json"), Kind::Note).result == Transcript::Refused);
    CHECK(readReply(200, geminiSays(R"({"speech":false,"text":"","title":""})"), Kind::Note).result == Transcript::NoSpeech);
    CHECK(readReply(200, geminiSays(R"({"speech":true,"items":[" "]})"), Kind::Todo).result == Transcript::NoSpeech);
    Transcript t = readReply(200, geminiSays(R"({"speech":true,"title":" Garden\nideas ","text":"\nOne.\n\nTwo.\n"})"), Kind::Note);
    CHECK(t.result == Transcript::Ok && t.title == "Garden ideas" && t.text == "One.\n\nTwo.");
    t = readReply(200, geminiSays(R"({"speech":true,"items":["- [ ] Buy  milk","Call\nSam","Buy milk"]})"), Kind::Todo);
    CHECK(t.items == (std::vector<std::string>{"Buy milk", "Call Sam"}));

    Recording r = recording(1798323240, Kind::Note);
    CHECK(fileName("a/b: \"c\"? [[d]]#.", r) == "a b c d" && fileName("...", r) == "Voice note 2026-12-26 14.14");
    CHECK(fileName(std::string(300, 'x'), r).size() == 80);
    r.text = "Hello.";
    CHECK(noteText(r) == "---\nrecorded: 2026-12-26T14:14:00\n---\nHello.\n" && notes::excerptOf(noteText(r)) == "Hello.");

    // The list, and recordings found after a power cut.
    Recordings l, back;
    r.items = {"a", "b\"c"}, r.error = "é", r.failed = true, r.stage = Stage::Ready, r.before = 3, r.path = "Inbox/x.md";
    l.list = {r};
    CHECK(Recordings::unpack(l.pack(), back) && back.pack() == l.pack() && back.list[0].before == 3);
    CHECK(!Recordings::unpack(l.pack().substr(0, 40), back) && !Recordings::unpack("", back));
    CHECK(l.adopt({{1798323240, 100}, {1798323300, 44 + 64000}}, true) && l.list.size() == 2 && l.list[0].seconds == 2 && !l.list[0].failed);
    CHECK(!l.adopt({{1798323240, 100}, {1798323300, 44 + 64000}}, true));
    Recordings lost;
    CHECK(lost.adopt({{5, 44}}, false) && lost.list[0].failed && !lost.list[0].when);
    l.list[0].stage = Stage::Saved;
    CHECK(l.expired(1798323300 + 29 * 86400).empty() && l.expired(1798323300 + 31 * 86400).size() == 1);

    // From voice to note and todos.
    voice::Config c{"some-model", {"My vault", "Todo.md", {}}, true, true};
    Server s;
    Gemini g;
    Pocket p;
    s.put("Todo.md", "- [ ] Old\r\n- [x] Buy milk");
    s.put("Inbox/Garden.md", "mine, not to be touched");
    p.all.list = {recording(1700000300, Kind::Todo), recording(1700000200, Kind::Note), recording(1700000100, Kind::Note)};
    g.says = {{1700000100, "Garden: tomatoes"}, {1700000200, ""}, {1700000300, "Buy milk|Old|Call Sam"}};
    CHECK(process(c, g, s, p) == 2);
    CHECK(s.notes["Inbox/Garden.md"].content == "mine, not to be touched" && s.notes["Inbox/Garden 2.md"].content.find("Garden: tomatoes") != std::string::npos);
    CHECK(s.notes["Todo.md"].content == "- [ ] Old\r\n- [x] Buy milk\r\n- [ ] Buy milk\r\n- [ ] Call Sam\r\n" && p.todo == s.notes["Todo.md"].content);
    CHECK(p.all.find(1700000200)->failed && g.calls == 3 && process(c, g, s, p) == 0 && g.calls == 3);
    // A wrong key: only one is tried, nothing is lost, and it goes on by itself later.
    p.all.list = {recording(1700000500, Kind::Note), recording(1700000400, Kind::Note)};
    g.says = {{1700000400, "A: a"}, {1700000500, "B: b"}};
    g.http = 400, g.error = key;
    CHECK(process(c, g, s, p) == 0 && g.calls == 4 && !p.all.list[1].failed && !p.all.list[1].error.empty() && p.all.list[1].tries == 0);
    g.http = 200;
    CHECK(process(c, g, s, p) == 2 && s.notes.count("Inbox/A.md") && s.notes.count("Inbox/B.md"));
    // Without a notes server it still transcribes, once.
    p.all.list = {recording(1700000600, Kind::Note)};
    g.says[1700000600] = "C: c";
    c.server = false;
    process(c, g, s, p), process(c, g, s, p);
    CHECK(g.calls == 7 && p.all.list[0].stage == Stage::Ready);

    // For Muse: a short one stays as it is, a long one is written down. Neither goes to the notes server.
    c.server = true;
    p.all.list = {recording(1700000800, Kind::Muse), recording(1700000700, Kind::Muse)};
    p.all.list[0].seconds = 20, p.all.list[1].seconds = 19;
    g.says[1700000800] = "Trip: Where to?";
    const size_t notes = s.notes.size();
    CHECK(!p.all.list[0].forMuse() && p.all.list[1].forMuse());
    CHECK(process(c, g, s, p) == 0 && process(c, g, s, p) == 0 && g.calls == 8 && s.notes.size() == notes);
    CHECK(p.all.list[0].stage == Stage::Ready && p.all.list[0].forMuse() && !p.all.list[0].text.empty() && p.all.list[0].path.empty() && p.all.list[1].stage == Stage::Waiting);
    CHECK(Recordings::unpack(p.all.pack(), back) && back.list[0].kind == Kind::Muse && back.list[0].forMuse());
}

// Lost answers, power cuts, a full card and edits by others: every recording must end up on the server exactly once.
void testVoiceRandom() {
    using namespace voice;
    for (int seed = 0; seed < 3000; seed++) {
        std::mt19937 rng(seed);
        const voice::Config c{"some-model", {"My vault", "Todo.md", {}}, true, true};
        Server s;
        Gemini g;
        Pocket p;
        s.put("Todo.md", rng() % 2 ? "# Todo\n- [ ] item 1\n" : "- [x] item 2");
        if (rng() % 2) s.put("Inbox/Note 3.md", "somebody else's");
        const int count = 1 + rng() % 5;
        std::vector<int64_t> dropped;
        for (int i = 1; i <= count; i++) {
            const int64_t id = 1700000000 + i;
            const bool todo = rng() % 2;
            g.says[id] = todo ? "task " + std::to_string(i) + "|other " + std::to_string(i) : "Note 3: words " + std::to_string(i);  // all with the same title
            p.all.list.insert(p.all.list.begin(), recording(id, todo ? Kind::Todo : Kind::Note));
        }
        p.disk = p.all.pack();
        const auto busy = [&](bool allowed) {
            s.before = !allowed ? std::function<void(int)>() : [&](int) {
                if (rng() % 5 == 0) s.put("Todo.md", "- [ ] new " + std::to_string(rng()) + "\n" + s.notes["Todo.md"].content);
                std::string& t = s.notes["Todo.md"].content;  // ticked right after it was added
                if (const size_t at = t.find("- [ ] task"); at != std::string::npos && rng() % 5 == 0) t[at + 3] = 'x';
                if (rng() % 9 == 0)  // a new voice note is extended in Obsidian
                    for (auto& [path, n] : s.notes)
                        if (n.content.find("words") != std::string::npos && n.content.find("more") == std::string::npos) n.content += "more";
            };
        };
        busy(true);
        for (int round = 0; round < 8; round++) {
            s.failAt = rng() % 3 ? -1 : s.calls + rng() % 5;
            s.loseReplyAt = rng() % 2 ? -1 : s.calls + rng() % 6;
            g.loseReply = rng() % 4 == 0;
            g.http = rng() % 6 ? 200 : 503;
            p.cardFull = rng() % 8 == 0;
            p.crashAt = rng() % 3 ? -1 : p.writes + rng() % 5;
            try {
                process(c, g, s, p);
            } catch (int) {  // switched off and on again: what the card holds counts
                CHECK(Recordings::unpack(p.disk, p.all));
            }
        }
        busy(false);
        s.failAt = s.loseReplyAt = p.crashAt = -1, g.loseReply = p.cardFull = false, g.http = 200;
        for (auto& r : p.all.list) r.failed = false, r.tries = 0;  // "Try again"
        for (int i = 0; i < 2; i++) process(c, g, s, p);
        for (const auto& r : p.all.list) {
            CHECK(r.stage == Stage::Saved);
            const std::string n = std::to_string(r.id - 1700000000);
            if (r.kind == Kind::Todo) {
                const std::string& t = s.notes["Todo.md"].content;
                CHECK(lines(t, "- [ ] task " + n) + lines(t, "- [x] task " + n) == 1 && lines(t, "- [ ] other " + n) == 1);
            } else {
                int copies = 0;
                for (const auto& [path, x] : s.notes) copies += x.content.find("words " + n + "\n") != std::string::npos;
                CHECK(copies == 1 && s.notes.at(r.path).content.find("words " + n + "\n") != std::string::npos);
            }
        }
        if (s.notes.count("Inbox/Note 3.md") && s.notes["Inbox/Note 3.md"].id == 2) CHECK(s.notes["Inbox/Note 3.md"].content == "somebody else's" || s.notes["Inbox/Note 3.md"].content.find("recorded") != std::string::npos);
    }
}
