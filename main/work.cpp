// Slow work, away from the screen task. "work" opens notes, saves files and runs the setup page;
// "sync" talks to the notes server, which can take minutes the first time.
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <optional>
#include "board/board.h"
#include "core/reader.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "notes/sync.h"
#include "services.h"
#include "voice/wav.h"

namespace {
constexpr const char* TAG = "work";
constexpr const char* kFolder = "/sd/inkpad/notes/";
constexpr const char *kTodoFile = "todo.txt", *kEditsFile = "edits.txt";
constexpr int64_t kAfterChangeMs = 3000, kRegularMs = 15 * 60 * 1000, kRetryMs = 5 * 60 * 1000;
constexpr size_t kMaxReply = 4 * 1024 * 1024;

enum class Job : uint8_t { Open, SaveEdits, OpenPortal, ClosePortal, Settings, Connect, CheckCard, TextSize, Beeps, Wifi, Recordings, Removed, ClearMuse, ListBooks, OpenBook, AddBooks, BookChanged };
struct Item {
    Job job;
    int size;
    int64_t id;
};
QueueHandle_t s_queue;
TaskHandle_t s_syncTask;

std::mutex s_mutex;  // for what follows. Never held while waiting for the card or the network.
work::View s_view;
notes::TodoFile s_todo;
NotesSettings s_settings;
std::string s_geminiKey, s_geminiModel;
int64_t s_due = -1;  // when to sync next; -1 = not planned
std::atomic<bool> s_busyPortal{false};  // the setup page has the radio; also ends a running sync
std::atomic<bool> s_syncing{false}, s_reload{false};
std::mutex s_todoFiles;  // both tasks save the todo files

constexpr const char *kBooks = "/sd/books/", *kShelfFile = "/sd/inkpad/books.json";
constexpr int64_t kSaveBooksMs = 20 * 1000;
App::BookRequest s_wanted;   // with s_mutex, like the next three
int s_wantedSize;
int64_t s_saveBooksAt = -1;  // -1: nothing to save
bool s_details = false;      // some titles are still to be read
std::mutex s_shelfFile;

int64_t nowMs() { return esp_timer_get_time() / 1000; }

template <class F>
void change(F f) {
    {
        std::lock_guard lock(s_mutex);
        f(s_view);
    }
    post(Msg::Changed);
}

// Call with s_mutex held.
void showTodos() {
    s_view.todos = std::make_shared<const std::vector<notes::Todo>>(notes::parseTodos(s_todo.shown()));
    s_view.sync.waiting = static_cast<int>(s_todo.edits.size());
}

bool saveTodos(bool content) {
    std::lock_guard files(s_todoFiles);
    std::string base, edits;
    {
        std::lock_guard lock(s_mutex);
        if (content) base = s_todo.base;
        edits = s_todo.packEdits();
    }
    // The content first: if the power goes in between, the next sync sees that the tick has already arrived.
    return (!content || sd::write(std::string(kFolder) + kTodoFile, base)) && sd::write(std::string(kFolder) + kEditsFile, edits);
}

void add(Job j, int size = 0, int64_t id = 0) {
    const Item i = {j, size, id};
    if (xQueueSend(s_queue, &i, 0) != pdTRUE) ESP_LOGE(TAG, "too much to do; dropped job %d", static_cast<int>(j));
}

void plan(int64_t delay) {
    {
        std::lock_guard lock(s_mutex);
        const int64_t at = nowMs() + delay;
        if (s_due < 0 || at < s_due) s_due = at;
    }
    if (s_syncTask) xTaskNotifyGive(s_syncTask);
}

class Card : public notes::Files {
public:
    bool read(const std::string& n, std::string& out) override { return sd::read(kFolder + n, out); }
    bool write(const std::string& n, const std::string& d) override { return sd::write(kFolder + n, d); }
    void remove(const std::string& n) override { sd::remove(kFolder + n); }
};

class Http : public notes::Api {  // keeps one connection open for the whole sync
public:
    explicit Http(const NotesSettings& s) : url_(s.url), token_(s.token) {}
    ~Http() { close(); }
    int call(const std::string& path, const std::string& body, std::string& reply) override {
        int status = once(path, body, reply);
        // The server may have closed an idle connection. Reading again is harmless; a change is left to the next sync.
        if (!status && body.empty() && !interrupted()) status = once(path, body, reply);
        return status;
    }
    static bool interrupted() { return s_busyPortal || soak::snapshot().running || musechat::snapshot().pairing() || net::state() != Wifi::Connected; }

private:
    static esp_err_t onEvent(esp_http_client_event_t* e) {
        auto* self = static_cast<Http*>(e->user_data);
        if (e->event_id == HTTP_EVENT_ON_DATA && self->reply_) {
            if (interrupted() || self->reply_->size() + e->data_len > kMaxReply) self->bad_ = true;
            if (self->bad_) return ESP_FAIL;
            self->reply_->append(static_cast<const char*>(e->data), e->data_len);
        }
        return ESP_OK;
    }
    void close() {
        if (client_) esp_http_client_cleanup(client_);
        client_ = nullptr;
    }
    int once(const std::string& path, const std::string& body, std::string& reply) {
        reply.clear();
        const std::string url = url_ + path;
        if (!client_) {
            esp_http_client_config_t cfg = {};
            cfg.url = url.c_str();
            cfg.timeout_ms = 15000;
            cfg.buffer_size = 4096;
            cfg.buffer_size_tx = 4096;  // the token alone can take 1.5 KB
            cfg.crt_bundle_attach = esp_crt_bundle_attach;
            cfg.disable_auto_redirect = true;  // so the token never goes elsewhere
            cfg.keep_alive_enable = true;
            cfg.user_agent = "inkpad";
            cfg.event_handler = onEvent;
            cfg.user_data = this;
            client_ = esp_http_client_init(&cfg);
            if (!client_) return 0;
            esp_http_client_set_header(client_, "token", token_.c_str());
            esp_http_client_set_header(client_, "x-client", "inkpad");
        }
        esp_http_client_set_url(client_, url.c_str());
        esp_http_client_set_method(client_, body.empty() ? HTTP_METHOD_GET : HTTP_METHOD_POST);
        esp_http_client_set_post_field(client_, body.empty() ? nullptr : body.data(), static_cast<int>(body.size()));
        if (body.empty()) esp_http_client_delete_header(client_, "Content-Type");
        else esp_http_client_set_header(client_, "Content-Type", "application/json");
        reply_ = &reply;
        bad_ = false;
        const esp_err_t err = esp_http_client_perform(client_);
        reply_ = nullptr;
        const int status = esp_http_client_get_status_code(client_);
        if (err == ESP_OK && !bad_ && esp_http_client_is_complete_data_received(client_)) return status;
        ESP_LOGW(TAG, "request failed: %s", esp_err_to_name(err));
        close();
        return 0;
    }
    std::string url_, token_;
    esp_http_client_handle_t client_ = nullptr;
    std::string* reply_ = nullptr;
    bool bad_ = false;
};

// Sends a recording from the card to Gemini as part of the request, a piece at a time.
class Gemini : public voice::Cloud {
public:
    explicit Gemini(const std::string& key) : key_(key) {}
    int transcribe(int64_t id, const std::string& before, const std::string& after, std::string& reply) override {
        const size_t audio = static_cast<size_t>(voicebox::audioBytes(id));
        if (!audio) {
            reply = "{}";
            return 400;  // unreadable: needs the person
        }
        esp_http_client_config_t cfg = {};
        cfg.url = "https://generativelanguage.googleapis.com/v1beta/interactions";
        cfg.method = HTTP_METHOD_POST;
        cfg.timeout_ms = 20000;
        cfg.buffer_size = 4096;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.disable_auto_redirect = true;
        cfg.user_agent = "inkpad";
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c) return 0;
        esp_http_client_set_header(c, "x-goog-api-key", key_.c_str());
        esp_http_client_set_header(c, "Content-Type", "application/json");
        esp_http_client_set_header(c, "Api-Revision", "2026-05-20");
        const int status = talk(c, id, audio, before, after, reply);
        esp_http_client_cleanup(c);
        return status;
    }

private:
    static bool put(esp_http_client_handle_t c, const std::string& s) {
        for (size_t at = 0; at < s.size();) {
            if (Http::interrupted()) return false;
            const int n = esp_http_client_write(c, s.data() + at, static_cast<int>(std::min<size_t>(s.size() - at, 8192)));
            if (n <= 0) return false;
            at += n;
        }
        return true;
    }
    static bool body(esp_http_client_handle_t c, int64_t id, size_t audio, const std::string& before, const std::string& after) {
        const std::string header = voice::wavHeader(audio);
        voice::Base64 b;
        std::string out = before;
        b.add(reinterpret_cast<const uint8_t*>(header.data()), header.size(), out);
        std::vector<uint8_t> piece(24 * 1024);
        for (size_t at = 0; at < audio;) {
            const size_t n = voicebox::readAudio(id, at, piece.data(), std::min(piece.size(), audio - at));
            if (!n) return false;
            b.add(piece.data(), n, out);
            at += n;
            if (!put(c, out)) return false;
            out.clear();
        }
        b.finish(out);
        return put(c, out + after);
    }
    static int talk(esp_http_client_handle_t c, int64_t id, size_t audio, const std::string& before, const std::string& after, std::string& reply) {
        const size_t total = before.size() + voice::Base64::length(audio + voice::kWavHeader) + after.size();
        esp_err_t err = esp_http_client_open(c, static_cast<int>(total));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Gemini: %s", esp_err_to_name(err));
            return 0;
        }
        // If it stops listening halfway, it may have said why.
        const bool sent = body(c, id, audio, before, after);
        if (Http::interrupted()) return 0;
        // The answer takes a while for a long recording: wait in steps, so sleep and the setup page don't have to.
        esp_http_client_set_timeout_ms(c, 5000);
        int64_t length = -1;
        for (int i = 0; i < (sent ? 24 : 1); i++) {
            length = esp_http_client_fetch_headers(c);
            if (length != -ESP_ERR_HTTP_EAGAIN || Http::interrupted()) break;
        }
        const int status = esp_http_client_get_status_code(c);
        if (length < 0 || status < 200) return 0;
        char b[1024];
        while (reply.size() < 256 * 1024 && !Http::interrupted()) {
            const int n = esp_http_client_read(c, b, sizeof b);
            if (n == -ESP_ERR_HTTP_EAGAIN) continue;
            if (n <= 0) break;
            reply.append(b, n);
        }
        if (!esp_http_client_is_complete_data_received(c)) return 0;
        // Half a recording must never count as a transcript.
        return sent || status != 200 ? status : 0;
    }
    std::string key_;
};

class NotesHost : public notes::Host {
public:
    bool cancelled() override { return Http::interrupted(); }
    void progress(int done, int total) override {
        if (done % 5 && done + 1 != total) return;  // the screen is slow
        change([&](work::View& v) { v.sync.done = done, v.sync.total = total; });
    }
    void publish(const notes::Library& l) override {
        auto copy = std::make_shared<const notes::Library>(l);
        change([&](work::View& v) { v.library = copy; });
    }
    std::vector<notes::Edit> edits() override {
        std::lock_guard lock(s_mutex);
        return s_todo.edits;
    }
    bool accepted(const notes::Edit& e, const std::string& content) override {
        change([&](work::View&) { s_todo.accepted(e, content), showTodos(); });
        return saveTodos(true);
    }
    bool rejected(const notes::Edit& e) override {
        change([&](work::View&) { s_todo.rejected(e), showTodos(); });
        return saveTodos(false);
    }
    bool todoContent(const std::string& content) override {
        bool same;
        {
            std::lock_guard lock(s_mutex);
            same = s_todo.base == content;
        }
        if (same) return true;
        change([&](work::View&) { s_todo.base = content, showTodos(); });
        return saveTodos(true);
    }
};

std::string clock() {
    const time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    char b[16];
    strftime(b, sizeof b, "%I:%M %p", &t);
    return b[0] == '0' ? b + 1 : b;
}

void syncOnce(notes::Library& library) {
    NotesSettings s;
    voice::Config vc;
    std::string key;
    {
        std::lock_guard lock(s_mutex);
        s = s_settings;
        key = s_geminiKey;
        vc.model = s_geminiModel;
        s_due = -1;
    }
    vc.notes = {s.vault, s.todoPath, {}};
    vc.gemini = !key.empty();
    vc.server = s.complete();
    if (s.complete()) change([](work::View& v) { v.sync.state = Sync::Running, v.sync.done = v.sync.total = 0; });
    const int64_t start = nowMs();
    heap_caps_monitor_local_minimum_free_size_start();
    Http http(s);
    Card card;
    NotesHost app;
    int sent = 0;
    if (voicebox::anyWaiting()) {
        Gemini gemini(key);
        sent = voicebox::send(vc, gemini, http, Http::interrupted, [&](const std::string& c) { return app.todoContent(c); });
        if (voicebox::forMuse().id) add(Job::Recordings);  // written down just now; the other task passes it on
    }
    notes::SyncResult r;
    if (s.complete() && !Http::interrupted()) r = notes::sync({s.vault, s.todoPath, notes::splitFolders(s.folders)}, http, card, app, library);
    const unsigned low = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024;
    heap_caps_monitor_local_minimum_free_size_stop();
    const bool cut = Http::interrupted();
    change([&](work::View& v) {
        v.sync.state = !s.complete() ? Sync::NotSetUp : cut ? Sync::Idle : r.error.empty() ? Sync::Done : Sync::Failed;
        v.sync.error = cut ? "" : r.error;
        if (!s.complete()) return;
        if (!cut && r.error.empty()) v.sync.last = clock(), v.sync.notice = r.notice, v.syncs++;
        else if (!r.notice.empty()) v.sync.notice = r.notice;
    });
    // Counts only; never names or contents.
    diag::log("sync: " + (cut ? std::string("interrupted") : r.error.empty() ? "done" : r.error) + ", " + std::to_string((nowMs() - start) / 1000) + " s, " +
              std::to_string(r.fetched) + " fetched, " + std::to_string(r.removed) + " removed, " + std::to_string(sent) + " recordings sent, " + std::to_string(library.notes.size()) +
              " notes, internal memory " + std::to_string(low) + " KB lowest, stack left " + std::to_string(uxTaskGetStackHighWaterMark(nullptr)));
    plan(cut || !r.error.empty() || voicebox::anyWaiting() ? kRetryMs : kRegularMs);
}

void syncTask(void*) {
    diag::watchTask();
    notes::Library library;
    bool loaded = false;
    while (true) {
        int64_t wait = 1000;
        bool ready;
        {
            std::lock_guard lock(s_mutex);
            if (s_reload.exchange(false)) loaded = false;
            if (!loaded && s_view.library) library = *s_view.library, loaded = true;
            ready = loaded && (s_settings.complete() || !s_geminiKey.empty()) && s_due >= 0 && nowMs() >= s_due;
            s_syncing = ready;  // set before looking at s_busyPortal, which newSettings() sets before looking at this
        }
        if (ready && !Http::interrupted() && sd::mounted()) syncOnce(library);
        s_syncing = false;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait));
    }
}

// ---- Books ----

class BookFile : public books::Source {  // reads ahead, because opening the file each time is slow
public:
    explicit BookFile(const std::string& path) : path_(path), size_(sd::size(path)), piece_(32 * 1024) {}
    int64_t size() override { return size_; }
    size_t read(size_t at, void* to, size_t n) override {
        size_t done = 0;
        while (done < n) {
            if (at < from_ || at >= from_ + have_) {
                from_ = at;
                have_ = sd::readAt(path_, at, piece_.data(), piece_.size());
                if (!have_) break;
            }
            const size_t part = std::min(n - done, from_ + have_ - at);
            memcpy(static_cast<uint8_t*>(to) + done, piece_.data() + (at - from_), part);
            done += part, at += part;
        }
        return done;
    }

private:
    std::string path_;
    int64_t size_;
    size_t from_ = 0, have_ = 0;
    std::vector<uint8_t> piece_;
};

std::unique_ptr<books::Source> bookFile(const std::string& path) {
    auto f = std::make_unique<BookFile>(kBooks + path);
    if (f->size() < 0) return nullptr;
    return f;
}
std::optional<Reader> s_reader(bookFile);  // work task only

// Call with s_mutex held. Others may still be reading the old one, so it is replaced.
template <class F>
void changeShelf(F f) {
    auto s = s_view.shelf ? std::make_shared<books::Shelf>(*s_view.shelf) : std::make_shared<books::Shelf>();
    f(*s);
    s->sort();
    s_view.shelf = s;
    if (s_saveBooksAt < 0) s_saveBooksAt = nowMs() + kSaveBooksMs;
}

void saveShelf() {
    std::lock_guard file(s_shelfFile);
    std::shared_ptr<const books::Shelf> shelf;
    {
        std::lock_guard lock(s_mutex);
        if (s_saveBooksAt < 0) return;
        s_saveBooksAt = -1;
        shelf = s_view.shelf;
    }
    if (const std::string s = shelf->pack(); s.empty() || !sd::write(kShelfFile, s)) {
        ESP_LOGW(TAG, "the list of books wasn't saved");
        std::lock_guard lock(s_mutex);
        if (s_saveBooksAt < 0) s_saveBooksAt = nowMs() + kSaveBooksMs;
    }
}

void lookForBooks() {
    change([](work::View& v) { v.lookingForBooks = true; });
    std::vector<std::pair<std::string, int64_t>> files;
    const bool ok = sd::tree(kBooks, 4, files);
    change([&](work::View& v) {
        v.lookingForBooks = false;
        if (!ok) return;
        const auto same = [&] {
            size_t found = 0, books = 0;
            for (const auto& [path, bytes] : files) {
                if (!books::isBook(path)) continue;
                books++;
                const auto* e = v.shelf ? v.shelf->find(books::idOf(path)) : nullptr;
                found += e && e->here && e->bytes == bytes;
            }
            return v.shelf && found == books && static_cast<int>(books) == v.shelf->count();
        };
        if (!same()) changeShelf([&](books::Shelf& s) { s.adopt(files); });
        s_details = true;
    });
}

void bookChanged(int64_t id) {
    s_reader.emplace(bookFile);  // it may still hold the old file
    {
        std::lock_guard lock(s_mutex);
        s_view.reading = {};
        changeShelf([&](books::Shelf& s) {
            if (books::Entry* e = s.find(id)) e->bytes = -1;  // so that its title is read again, even if the size is the same
        });
    }
    lookForBooks();
    change([](work::View& v) { v.bookChanges++; });
}

// Reads the title and author of one book that is new.
void nextDetails() {
    std::shared_ptr<const books::Shelf> shelf;
    {
        std::lock_guard lock(s_mutex);
        shelf = s_view.shelf;
    }
    static int64_t s_shown;
    for (const auto& e : shelf->list) {
        if (!e.here || e.known) continue;
        std::string title, author, error;
        const auto f = bookFile(e.path);
        if (f) error = books::details(*f, e.path, title, author);
        std::lock_guard lock(s_mutex);
        changeShelf([&](books::Shelf& s) {
            books::Entry* x = s.find(e.id);
            if (!x) return;
            x->known = true, x->error = f ? error : "This book can't be read.";
            if (!title.empty()) x->title = title;
            x->author = author;
        });
        if (nowMs() - s_shown > 2000) s_shown = nowMs(), post(Msg::Changed);  // the screen is slow
        return;
    }
    {
        std::lock_guard lock(s_mutex);
        s_details = false;
    }
    post(Msg::Changed);
}

void openBook() {
    App::BookRequest r;
    std::string path;
    int size;
    {
        std::lock_guard lock(s_mutex);
        r = s_wanted, size = s_wantedSize;
        if (r.number == s_view.reading.request) return;  // several were asked for, and the last is answered already
        if (const auto* e = s_view.shelf ? s_view.shelf->find(r.id) : nullptr) path = e->path;
    }
    const int64_t start = nowMs();
    Reading answer;
    if (path.empty()) answer.request = r.number, answer.error = "This book isn't on the SD card any more.";
    else answer = s_reader->open(r, path, size);
    ESP_LOGI(TAG, "book: %d ms, section %d of %u, %d pages, %u KB external free", static_cast<int>(nowMs() - start), answer.part ? answer.part->section + 1 : 0,
             answer.book ? static_cast<unsigned>(answer.book->sections.size()) : 0, answer.part ? answer.part->count() : 0,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    change([&](work::View& v) { v.reading = answer; });
}

// Hands a recording to the Muse chat once that is free.
bool toMuse() {
    const voice::Recording r = voicebox::forMuse();
    if (!r.id || !musechat::ask(r)) return false;
    voicebox::sentToMuse(r.id);
    voicebox::saveList();
    return true;
}

// Whatever can wait until nothing else is asked for. Returns how long to sleep, or 0 if there is more to do.
int64_t inBetween() {
    if (toMuse()) return 0;
    if (s_reader->ahead()) return s_reader->prepare(), 0;
    bool details;
    int64_t save;
    {
        std::lock_guard lock(s_mutex);
        details = s_details && s_view.shelf, save = s_saveBooksAt;
    }
    if (details) return nextDetails(), 0;
    if (save >= 0 && nowMs() >= save) return saveShelf(), 0;
    return save >= 0 ? std::max<int64_t>(20, save - nowMs()) : 60 * 1000;
}

void load() {
    auto library = std::make_shared<notes::Library>();
    std::string s, base, edits, list;
    if (sd::read(std::string(kFolder) + notes::kIndexFile, s)) notes::Library::unpack(s, *library);
    sd::read(std::string(kFolder) + kTodoFile, base);
    sd::read(std::string(kFolder) + kEditsFile, edits);
    auto shelf = std::make_shared<books::Shelf>();
    // A damaged list is put aside, not overwritten: it holds the places in the books.
    if (sd::read(kShelfFile, list) && !books::Shelf::unpack(list, *shelf)) sd::write(std::string(kShelfFile) + ".damaged", list);
    const NotesSettings settings = settings::notes();
    const std::string key = settings::geminiKey(), model = settings::geminiModel();
    change([&](work::View& v) {
        s_settings = settings;
        s_geminiKey = key, s_geminiModel = model;
        v.gemini = !key.empty();
        s_todo.base = base;
        s_todo.unpackEdits(edits);
        v.library = library;
        v.shelf = shelf;
        v.sync.state = settings.complete() ? Sync::Idle : Sync::NotSetUp;
        showTodos();
    });
    voicebox::load();
    musechat::load();
    ESP_LOGI(TAG, "%u notes on the card", static_cast<unsigned>(library->notes.size()));
    if (settings.complete() || !key.empty()) plan(0);
}

void openNote(int64_t id, int size) {
    std::shared_ptr<const notes::Library> library;
    {
        std::lock_guard lock(s_mutex);
        library = s_view.library;
    }
    const notes::Note* n = library ? library->find(id) : nullptr;
    std::string text;
    if (!n || !sd::read(kFolder + notes::noteFile(id), text)) {
        change([&](work::View& v) { v.docFailed = id; });
        return;
    }
    const auto doc = layoutNote(id, n->path, changedText(n->changed, time(nullptr)), text, size);
    change([&](work::View& v) { v.doc = doc, v.docFailed = 0; });
}

void newSettings() {
    vTaskDelay(pdMS_TO_TICKS(1500));  // let the phone receive the answer
    portal::close();
    s_busyPortal = true;
    while (s_syncing) vTaskDelay(pdMS_TO_TICKS(50));  // it still uses the old settings; it ends soon
    const NotesSettings now = settings::notes();
    const std::string key = settings::geminiKey(), model = settings::geminiModel();
    NotesSettings old;
    {
        std::lock_guard lock(s_mutex);
        old = s_settings;
    }
    // Another vault or todo file: what is on the card belongs to the old one.
    const bool otherVault = now.url != old.url || now.vault != old.vault, otherTodo = otherVault || now.todoPath != old.todoPath;
    change([&](work::View& v) {
        s_settings = now;
        s_geminiKey = key, s_geminiModel = model;
        v.gemini = !key.empty();
        s_reload = true;
        if (otherVault) v.library = std::make_shared<const notes::Library>();
        if (otherTodo) s_todo = {};
        v.sync.state = now.complete() ? Sync::Idle : Sync::NotSetUp;
        v.sync.error.clear(), v.sync.notice.clear();
        v.portal = Portal::Off;
        showTodos();
    });
    if (otherVault) sd::write(std::string(kFolder) + notes::kIndexFile, notes::Library{}.pack());
    if (otherTodo) saveTodos(true);
    s_busyPortal = false;
    net::start();
    if (now.complete() || !key.empty()) plan(0);
}

void openPortal() {
    s_busyPortal = true;  // also stops a sync
    musechat::cancel();
    for (int i = 0; i < 500 && musechat::active(); i++) vTaskDelay(pdMS_TO_TICKS(50));
    const bool ok = portal::open();
    if (!ok) s_busyPortal = false;
    change([&](work::View& v) { v.portal = ok ? Portal::Open : Portal::Failed; });
    if (!ok) net::start();
}

void workTask(void*) {
    diag::watchTask();
    sd::mount();
    load();
    Item i;
    int64_t wait = 0;
    while (true) {
        if (xQueueReceive(s_queue, &i, pdMS_TO_TICKS(wait)) != pdTRUE) {
            wait = inBetween();
            continue;
        }
        wait = 0;
        switch (i.job) {
            case Job::Open: openNote(i.id, i.size); break;
            case Job::SaveEdits: saveTodos(false); break;
            case Job::OpenPortal: openPortal(); break;
            case Job::ClosePortal:
                portal::close();
                s_busyPortal = false;
                change([](work::View& v) { v.portal = Portal::Off; });
                net::start();
                plan(0);
                break;
            case Job::Settings: newSettings(); break;
            case Job::Connect: net::start(); break;
            case Job::CheckCard: {
                int total = 0, free = 0;
                if (sd::mount() && sd::space(&total, &free)) change([&](work::View& v) { v.sdTotalMb = total, v.sdFreeMb = free; });
                break;
            }
            case Job::TextSize:
                settings::saveTextSize(i.size);
                musechat::setTextSize(i.size);
                break;
            case Job::ClearMuse: musechat::clear(); break;
            case Job::Beeps: settings::saveBeeps(i.size); break;
            case Job::Wifi:
                settings::saveWifiOn(net::allowed());  // the last press counts
                if (net::allowed()) net::start(), plan(0);
                else net::stop();
                break;
            case Job::Recordings:
                voicebox::saveList();
                if (i.size) plan(0);
                break;
            case Job::Removed: voicebox::forget(i.id); break;
            case Job::ListBooks: lookForBooks(); break;
            case Job::OpenBook: openBook(); break;
            case Job::BookChanged: bookChanged(i.id); break;
            case Job::AddBooks:
                if (i.size) bookpage::open();
                else bookpage::close();
                break;
        }
    }
}

}  // namespace

void work::init() {
    s_queue = xQueueCreate(32, sizeof(Item));
    ESP_ERROR_CHECK(s_queue ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(workTask, "work", 10240, nullptr, 4, nullptr, 0) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(syncTask, "sync", 14336, nullptr, 3, &s_syncTask, 0) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}

work::View work::view() {
    std::lock_guard lock(s_mutex);
    return s_view;
}

bool work::toggleTodo(const std::string& line) {
    {
        std::lock_guard lock(s_mutex);
        if (!s_todo.toggle(line)) return false;
        showTodos();
    }
    add(Job::SaveEdits);
    {
        std::lock_guard lock(s_mutex);  // wait a little for more ticks, and count again from the last one
        s_due = nowMs() + kAfterChangeMs;
    }
    return true;
}

void work::openNote(int64_t id, int textSize) { add(Job::Open, textSize, id); }
void work::syncNow() { plan(0); }
void work::openPortal() {
    change([](View& v) { v.portal = Portal::Opening; });
    add(Job::OpenPortal);
}
void work::closePortal() { add(Job::ClosePortal); }
void work::settingsChanged() { add(Job::Settings); }
void work::connect() { add(Job::Connect); }
void work::checkCard() { add(Job::CheckCard); }
void work::saveTextSize(int size) { add(Job::TextSize, size); }
void work::saveBeeps(bool on) { add(Job::Beeps, on); }
void work::switchWifi(bool on) {
    net::allow(on);
    add(Job::Wifi);
}
void work::recordingsChanged(bool send) { add(Job::Recordings, send); }
void work::clearMuse() { add(Job::ClearMuse); }
void work::recordingRemoved(int64_t id) { add(Job::Removed, 0, id); }

void work::addBooks(bool open) {
    if (open) bookpage::opening();
    add(Job::AddBooks, open);
}
int work::bookChanged(int64_t id) {
    const int before = view().bookChanges;
    add(Job::BookChanged, 0, id);
    return before;
}
void work::listBooks() { add(Job::ListBooks); }
void work::openBook(const App::BookRequest& r, int textSize) {
    {
        std::lock_guard lock(s_mutex);
        s_wanted = r, s_wantedSize = textSize;
    }
    add(Job::OpenBook);
}
void work::bookMoved(const App::BookPlace& p) {
    const int64_t now = time(nullptr);
    {
        std::lock_guard lock(s_mutex);
        if (!s_view.shelf || !s_view.shelf->find(p.id)) return;
        changeShelf([&](books::Shelf& s) {
            const int64_t last = s.list[0].opened;
            books::Entry* e = s.find(p.id);
            e->section = p.section, e->offset = p.offset, e->percent = p.percent;
            e->opened = std::max(now, last);  // stays the first in the list even if the clock was wrong
            if (s.list[0].id != p.id && e->opened == last) e->opened++;
        });
    }
}
void work::saveBooks() { saveShelf(); }
