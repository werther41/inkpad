// The sync code against a real Fast Note Sync server: live URL TOKEN VAULT. Started by run.py, with a throwaway server.
#include <curl/curl.h>
#include <cstdio>
#include <map>
#include "../host/check.h"
#include "cJSON.h"
#include "notes/sync.h"
int checks = 0;
using namespace notes;

struct Http : Api {
    std::string url, token;
    CURL* c = curl_easy_init();
    int calls = 0;
    static size_t take(char* p, size_t, size_t n, void* out) { return static_cast<std::string*>(out)->append(p, n), n; }
    int call(const std::string& path, const std::string& body, std::string& reply) override {
        calls++;
        reply.clear();
        curl_easy_reset(c);
        curl_slist* h = curl_slist_append(nullptr, ("token: " + token).c_str());
        h = curl_slist_append(h, "x-client: inkpad");
        h = curl_slist_append(h, "User-Agent: inkpad");
        if (!body.empty()) {
            h = curl_slist_append(h, "Content-Type: application/json");
            curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str());
        }
        curl_easy_setopt(c, CURLOPT_URL, (url + path).c_str());
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, take);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &reply);
        curl_easy_setopt(c, CURLOPT_TIMEOUT, 15L);
        long status = 0;
        if (curl_easy_perform(c) == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
        curl_slist_free_all(h);
        return static_cast<int>(status);
    }
};
struct Card : Files {
    std::map<std::string, std::string> files;
    bool read(const std::string& n, std::string& o) override { return files.count(n) ? o = files[n], true : false; }
    bool write(const std::string& n, const std::string& d) override { return files[n] = d, true; }
    void remove(const std::string& n) override { files.erase(n); }
};
struct Phone : Host {
    TodoFile todo;
    bool cancelled() override { return false; }
    void progress(int, int) override {}
    void publish(const Library&) override {}
    std::vector<Edit> edits() override { return todo.edits; }
    bool accepted(const Edit& e, const std::string& c) override { return todo.accepted(e, c), true; }
    bool rejected(const Edit& e) override { return todo.rejected(e), true; }
    bool todoContent(const std::string& c) override { return todo.base = c, true; }
};

int main(int argc, char** argv) {
    CHECK(argc == 4);
    Http api;
    api.url = argv[1], api.token = argv[2];
    const Config cfg{argv[3], "Lists/Todo é & co.md", {}};
    Card card;
    Phone phone;
    Library lib;
    const auto go = [&](const char* what) {
        const int before = api.calls;
        const SyncResult r = sync(cfg, api, card, phone, lib);
        printf("%-28s fetched %d, removed %d, %zu notes, %d requests %s%s\n", what, r.fetched, r.removed, lib.notes.size(), api.calls - before, r.error.c_str(), r.notice.c_str());
        return r;
    };
    SyncResult r = go("first sync");
    CHECK(r.error.empty() && r.notice.empty() && r.fetched == 131 && lib.notes.size() == 131);
    for (const auto& n : lib.notes)
        if (n.path == "Folder one/Note 7.md") CHECK(card.files[noteFile(n.id)] == "# Note 7\n\nText é 7\n" && n.excerpt == "Text é 7");
    r = go("nothing new");
    CHECK(r.error.empty() && r.fetched == 0 && r.removed == 0);
    const std::string original = phone.todo.base;
    CHECK(original.find("\r\n") != std::string::npos);
    CHECK(phone.todo.toggle("- [ ] Buy milk") && phone.todo.toggle("\t- [ ] $1 \\d+ (a|b)") && phone.todo.toggle("[ ] Bare"));
    r = go("three ticks");
    std::string want = original;
    want.replace(want.find("- [ ] Buy milk\r"), 5, "- [x]");
    want.replace(want.find("\t- [ ] $1"), 6, "\t- [x]");
    want.replace(want.find("[ ] Bare"), 3, "[x]");
    std::string reply;
    CHECK(api.call("/api/note?vault=" + urlEscape(cfg.vault) + "&path=" + urlEscape(cfg.todoPath), "", reply) == 200);
    cJSON* j = cJSON_Parse(reply.c_str());
    const std::string now = cJSON_GetObjectItem(cJSON_GetObjectItem(j, "data"), "content")->valuestring;
    cJSON_Delete(j);
    CHECK(r.error.empty() && r.notice.empty() && phone.todo.edits.empty() && now == want && phone.todo.base == want);
    go("after the ticks");
    // A tick that no longer matches must change nothing.
    phone.todo.edits = {{"- [ ] Not there", "- [x] Not there"}};
    r = go("tick on a missing line");
    CHECK(r.error.empty() && !r.notice.empty() && phone.todo.base == want);
    Config wrong = cfg;
    wrong.vault = "No such vault";
    r = sync(wrong, api, card, phone, lib);
    printf("wrong vault: %s\n", r.error.c_str());
    CHECK(!r.error.empty() && !lib.notes.empty());
    api.token += "x";
    r = go("wrong token");
    CHECK(!r.error.empty() && !lib.notes.empty());
    printf("All %d checks passed against the real server\n", checks);
}
