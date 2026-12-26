// The notes, todos and sync, against a stand-in for the Fast Note Sync server.
#include <algorithm>
#include <map>
#include <memory>
#include <random>
#include "cJSON.h"
#include "check.h"
#include "core/app.h"
#include "core/text.h"
#include "notes/sync.h"

using namespace notes;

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
    // Without a list marker, and without a line ending at the end.
    const std::string bare = "[x] test todo 1\n[ ] test todo 2";
    const auto b = parseTodos(bare);
    CHECK(b.size() == 2 && b[0].done && !b[1].done && b[1].text == "test todo 2" && toggled(b[1].line) == "[x] test todo 2");
    CHECK(parseTodos("[a](b)\n[ ](c)\n[[x]] y\n[1]: http://a\n[^1] note\n").empty());
    for (const std::string& file : {bare, std::string("- [ ] test todo 2\n[ ] test todo 2\n  [ ] test todo 2 more"), std::string("[ ] test todo 2")}) {
        CHECK(prepare(file, {"[ ] test todo 2", "[x] test todo 2"}, find, with) == Match::Ready);
        std::string changed = file;
        changed.replace(changed.find(find), find.size(), with);
        const auto before = parseTodos(file), now = parseTodos(changed);
        CHECK(now.size() == before.size());
        for (size_t i = 0; i < now.size(); i++) CHECK(now[i].line == (before[i].line == "[ ] test todo 2" ? "[x] test todo 2" : before[i].line));
    }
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
        for (const auto& p : d->pages) {
            CHECK(!p.empty());
            int last = 0;
            for (const auto& l : p) {
                CHECK(l.y > last && l.y < kHeight - 50 && l.x + textWidth(l.text, *l.font) <= kWidth - 20);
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
static void testRandomButtons() {
    std::mt19937 rng(1);
    App a;
    Model m;
    std::vector<uint8_t> frame(kFrameBytes);
    int seen[16] = {}, opened = 0, ticked = 0;
    TodoFile todo;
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
            m.muse.phase = static_cast<MusePhase>(rng() % 9);
            m.soak.running = rng() % 10 == 0;
            m.now = 1700000000 + rng();
        }
        m.todos = rng() % 200 ? std::make_shared<std::vector<Todo>>(parseTodos(todo.shown())) : nullptr;
        const ButtonEvent e = {static_cast<Button>(rng() % 5), rng() % 4 ? Press::Tap : Press::Hold};
        const Action act = a.onButton(e, m);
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
            if (!todo.toggle(a.todoLine())) {  // only if that would make two lines the same
                CHECK(todo.shown().find(toggled(a.todoLine()) + "\n") != std::string::npos);
                a.say("Can't");
            }
        }
        if (act == Action::SaveTextSize) m.textSize = a.textSize();
        if (rng() % 50 == 0) {
            const Place p = a.place();
            App woke;
            woke.restore(p);
            if (a.screen() != Screen::PowerMenu) CHECK(woke.screen() == a.screen());
            a = woke;
        }
        seen[static_cast<int>(a.screen())]++;
        if (i % 4 == 0) {
            Canvas c(frame.data());
            a.render(c, m);
        }
    }
    for (int s = 0; s <= static_cast<int>(Screen::PowerMenu); s++) CHECK(seen[s] > 20);
    CHECK(opened > 100 && ticked > 100);
    // From anywhere, holding the middle button leads home.
    m.portal = Portal::Off, m.soak.running = false, m.muse.phase = MusePhase::Ready;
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
void testButtonsRandom() { testRandomButtons(); }
