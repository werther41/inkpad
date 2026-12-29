// Everything about Muse that takes time: one background task pairs or talks, so the screen never waits for the network.
// The conversation is kept on the SD card, because inkpad sleeps often.
#include <algorithm>
#include <mutex>
#include "board/board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "services.h"
#include "muse_parts.h"
#include "voice/wav.h"
#include "notes/library.h"

namespace {
constexpr const char *TAG = "muse", *kFile = "/sd/inkpad/muse.json";
constexpr int64_t kLingerMs = 2 * 60 * 1000;  // stays connected this long after the screen was left
std::mutex s_mutex;  // for what follows; never held while waiting for the card, the network or a layout
MuseState s_state;
muse::Chat s_chat;
bool s_loaded, s_question, s_sent;  // s_question: someone waits for an answer. s_sent: it is on its way.
int64_t s_asked;                    // its place in the chat
bool s_open;                        // the Muse screen is showing
int64_t s_openAt;                   // when it last was
bool s_gaveUp;                      // connecting failed; the person decides when to try again
int s_size = 1;
muse::Health s_health;
std::mutex s_layout, s_files;
std::atomic<bool> s_active{false}, s_cancel{false}, s_saving{false}, s_pairNext{false};

int64_t nowMs() { return esp_timer_get_time() / 1000; }
int freeKb() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024; }

template <class F>
void change(F f) {
    {
        std::lock_guard lock(s_mutex);
        f(s_state);
        s_state.waiting = s_question;
    }
    post(Msg::Changed);
}

// Lays out what is new or changed. `all`: the text size is another one.
void layout(int64_t changed, bool all = false) {
    std::lock_guard one(s_layout);
    std::vector<muse::Exchange> list;
    std::vector<std::shared_ptr<const Document>> old, docs;
    int size;
    {
        std::lock_guard lock(s_mutex);
        list = s_chat.list, old = s_state.talk, size = s_size;
    }
    for (const auto& e : list) {
        std::shared_ptr<const Document> d;
        if (!all && e.id != changed)
            for (const auto& o : old)
                if (o->id == e.id) d = o;
        // A long question in full would push the answer pages away.
        const std::string you = e.you.empty() ? e.spoken ? "(a spoken message)" : "" : e.spoken || e.you.size() <= 300 ? e.you : notes::cutUtf8(e.you, 280) + "…";
        docs.push_back(d ? d : layoutTalk(e.id, you, e.muse, e.error, size));
    }
    change([&](MuseState& m) { m.talk = docs; });
}

void save() {
    std::lock_guard files(s_files);
    std::string s;
    {
        std::lock_guard lock(s_mutex);
        if (!s_loaded) return;  // never replace a chat that wasn't read
        s = s_chat.pack();
    }
    if (!s.empty()) sd::write(kFile, s);
}

template <class F>
void editAsked(F f) {
    int64_t id;
    {
        std::lock_guard lock(s_mutex);
        id = s_asked;
        if (muse::Exchange* e = s_chat.find(id)) f(*e);
    }
    layout(id);
}

MusePhase resting() {
    if (settings::museToken().empty()) return MusePhase::NoToken;
    muse::Tokens t;
    return settings::loadMuse(t) ? MusePhase::Off : MusePhase::NotPaired;
}

void note(MusePhase phase, const std::string& text) {
    if (s_cancel) return;  // keep showing "Stopping"
    change([&](MuseState& m) { m.phase = phase, m.note = text; });
}

class Phone : public musechat::Host {
public:
    bool stay() override {
        if (!net::allowed()) return false;
        std::lock_guard lock(s_mutex);
        return s_question || s_open || nowMs() - s_openAt < kLingerMs;
    }
    bool next(musechat::Question& q) override {
        std::string file = voicebox::kTalkFile;
        {
            std::lock_guard lock(s_mutex);
            if (!s_question || s_sent) return false;
            if (const muse::Exchange* e = s_chat.find(s_asked)) {
                if (!e->spoken) return q.text = e->you, true;
                if (e->recording) file = voicebox::audioFile(e->recording);
            }
        }
        const int64_t size = sd::size(file);
        if (size <= static_cast<int64_t>(voice::kWavHeader)) {
            failed("The recording is gone. Say it again.");
            return false;
        }
        q.audio = static_cast<size_t>(size);
        q.read = [file](size_t at, void* to, size_t n) { return sd::readAt(file, at, to, n); };
        return true;
    }
    muse::Health health() override {
        std::lock_guard lock(s_mutex);
        return s_health;
    }
    void sending() override {
        std::lock_guard lock(s_mutex);
        s_sent = true;
    }
    void phase(MusePhase p, const std::string& note = {}) override {
        if (!s_cancel) change([&](MuseState& m) { m.phase = p, m.note = note; });
    }
    void heard(const std::string& said) override {
        editAsked([&](muse::Exchange& e) { if (e.spoken) e.you = said; });
    }
    void answered(const std::string& text) override {
        editAsked([&](muse::Exchange& e) { e.muse = text, e.error.clear(); });
        sd::remove(voicebox::kTalkFile);  // while no new one can be recorded yet
        change([&](MuseState& m) { s_question = false, m.failed = false, m.unseen = !s_open; });
        save();
    }
    void failed(const std::string& why, const std::string& part = {}) override {
        editAsked([&](muse::Exchange& e) { e.error = why, e.muse = part; });
        change([&](MuseState& m) { s_question = false, m.failed = true; });
        save();
    }
};

void talk() {
    Phone host;
    std::string error;
    bool pairAgain = false;
    int quick = 0;
    while (!s_cancel && host.stay()) {
        host.phase(MusePhase::Connecting);
        for (int i = 0; i < 30 && !s_cancel && net::state() != Wifi::Failed && !net::wait(1000, nullptr); i++) {}
        if (s_cancel || !net::allowed()) break;
        if (net::state() != Wifi::Connected) {
            error = "No Wi-Fi connection.";
            break;
        }
        const int before = freeKb();
        const int64_t start = nowMs();
        const musechat::End e = musechat::serve(host, s_cancel, s_saving);
        // Never what was said.
        diag::log("muse: " + std::string(s_cancel ? "stopped" : e.error.empty() ? "hung up" : e.error) + ", " + std::to_string((nowMs() - start) / 1000) +
                  " s, internal memory " + std::to_string(before) + " KB before, " + std::to_string(e.freeLowKb) + " KB lowest while connecting, " +
                  std::to_string(freeKb()) + " KB after, stack left " + std::to_string(uxTaskGetStackHighWaterMark(nullptr)));
        error = e.error, pairAgain = e.pairAgain;
        if (!e.dropped) break;
        // Lost, not refused. Connect again, but not over and over.
        quick = nowMs() - start < 60 * 1000 ? quick + 1 : 0;
        if (quick >= 3) break;
        error.clear();
    }
    bool open;
    {
        std::lock_guard lock(s_mutex);
        open = s_question;
    }
    if (open) host.failed(s_cancel ? "inkpad stopped before this was sent." : !net::allowed() ? "Wi-Fi was turned off." : error.empty() ? "The connection to Muse was lost." : error);
    const MusePhase phase = resting();
    change([&](MuseState& m) {
        m.phase = pairAgain && phase == MusePhase::Off ? MusePhase::NotPaired : phase;
        m.note = s_cancel ? "" : error;
        s_gaveUp = !error.empty();
        if (s_gaveUp) m.failed = true;
    });
}

void pairUp() {
    net::stop();
    const int before = freeKb();
    note(MusePhase::Pairing, "Starting…");
    const std::string error = musechat::runPairing(settings::museToken(), s_cancel, note);
    diag::log("muse pairing: " + std::string(s_cancel ? "cancelled" : error.empty() ? "connected" : error) + ", internal memory " +
              std::to_string(before) + " KB before, " + std::to_string(freeKb()) + " KB after, stack left " +
              std::to_string(uxTaskGetStackHighWaterMark(nullptr)));
    net::start();
    const MusePhase phase = resting();
    const bool cancelled = s_cancel;
    change([&](MuseState& m) { m.phase = phase, m.note = cancelled ? "" : error, m.failed = false, s_gaveUp = !cancelled && !error.empty(); });
}

void museTask(void* pairFirst) {
    diag::watchTask();
    if (!pairFirst) talk();
    if (pairFirst || s_pairNext) {
        s_pairNext = false;
        s_cancel = false;
        pairUp();
    }
    diag::unwatchTask();
    s_active = false;
    post(Msg::Changed);
    vTaskDelete(nullptr);
}

void launch(bool pair) {
    if (s_active.exchange(true)) return;
    s_cancel = false;
    change([&](MuseState& m) { m.phase = pair ? MusePhase::Pairing : MusePhase::Connecting, m.note.clear(); });
    if (xTaskCreatePinnedToCore(museTask, "muse", 12288, pair ? &s_active : nullptr, 4, nullptr, 0) == pdPASS) return;
    ESP_LOGE(TAG, "no memory for the task");
    s_active = false;
    const MusePhase phase = resting();
    change([&](MuseState& m) { m.phase = phase, m.note = "Not enough memory. Turn inkpad off and on.", s_gaveUp = true, m.failed = true; });
}
}  // namespace

void musechat::load() {
    std::string s;
    muse::Chat c;
    if (!sd::mounted()) return;
    const bool there = sd::size(kFile) > 0;
    if (there && !sd::read(kFile, s)) return;  // the card failed just now
    if (there && !muse::Chat::unpack(s, c)) sd::write(std::string(kFile) + ".damaged", s);
    {
        std::lock_guard lock(s_mutex);
        if (s_question) return;  // asked before the card was read. Rare; the old chat stays on the card.
        // The power went while it was asking.
        if (!c.list.empty() && c.list.back().muse.empty() && c.list.back().error.empty()) c.list.back().error = "inkpad stopped before the answer came. Look in the Muse app on your phone.";
        s_chat = std::move(c);
        s_loaded = true;
    }
    layout(0, true);
}

void musechat::setTextSize(int size) {
    {
        std::lock_guard lock(s_mutex);
        s_size = size;
    }
    layout(0, true);
}

void musechat::clear() {
    {
        std::lock_guard lock(s_mutex);
        if (s_question) return;
        s_chat.list.clear();
        s_state.failed = false;
    }
    layout(0, true);
    save();
    sd::remove(voicebox::kTalkFile);
}

void musechat::refresh() {
    if (s_active) return;
    const MusePhase phase = resting();
    change([&](MuseState& m) { m.phase = phase, m.note.clear(), m.failed = false, s_gaveUp = false; });
}

MuseState musechat::snapshot() {
    std::lock_guard lock(s_mutex);
    return s_state;
}

void musechat::screenOpen(bool open) {
    bool start;
    {
        std::lock_guard lock(s_mutex);
        if (open) s_openAt = nowMs(), s_state.unseen = false;
        else if (s_open) s_gaveUp = false;  // coming back tries again
        s_open = open;
        start = (open || s_question) && !s_gaveUp && s_loaded && s_state.phase == MusePhase::Off;
    }
    if (start && !s_active && net::allowed() && (net::state() == Wifi::Connected || net::state() == Wifi::Connecting)) launch(false);
}

namespace {
bool begin(const voice::Recording* r) {
    int64_t id;
    {
        std::lock_guard lock(s_mutex);
        if (s_question || (r && (!s_loaded || !s_state.paired() || s_state.pairing()))) return false;
        muse::Exchange& e = s_chat.add();
        if (r && r->audioForMuse()) e.recording = r->id;
        else if (r) e.spoken = false, e.you = r->text;
        id = s_asked = e.id;
        s_question = true, s_sent = false, s_gaveUp = false;
        s_state.failed = false;
        s_state.waiting = true;
        s_state.note.clear();
    }
    layout(id);
    return true;
}
}  // namespace

void musechat::ask() { begin(nullptr); }
bool musechat::ask(const voice::Recording& r) {
    if (!begin(&r)) return false;
    save();
    return true;
}

void musechat::retry() {
    int64_t id = 0;
    {
        std::lock_guard lock(s_mutex);
        s_gaveUp = false;
        s_state.failed = false;
        s_state.note.clear();
        // Only the last one, whose recording is still there, and only if nothing came back.
        if (muse::Exchange* e = s_chat.list.empty() || s_question ? nullptr : &s_chat.list.back(); e && e->muse.empty() && !e->error.empty()) {
            e->error.clear();
            id = s_asked = e->id;
            s_question = true, s_sent = false;
            s_state.waiting = true;
        }
    }
    if (id) layout(id);
}

void musechat::pair() {
    if (s_active) {
        s_pairNext = true;
        s_cancel = true;
        change([](MuseState& m) { m.phase = MusePhase::Stopping, m.note.clear(); });
    } else {
        launch(true);
    }
}
void musechat::confirm() { pressConfirm(); }
void musechat::setPower(int battery, int millivolts, bool charging, bool usb) {
    std::lock_guard lock(s_mutex);
    s_health = {battery, millivolts, charging, usb};
}
bool musechat::active() { return s_active; }

void musechat::cancel() {
    if (!s_active) return;
    s_pairNext = false;
    s_cancel = true;
    change([](MuseState& m) { m.phase = MusePhase::Stopping, m.note.clear(); });
    if (!s_active) refresh();  // it ended just now
}

void musechat::stop(bool forSleep) {
    cancel();
    // Network waits end within 15 s. Sleep gives up after 2 s, unless a sign-in is being saved.
    for (int i = 0; i < 500 && s_active && (!forSleep || s_saving || i < 40); i++) {
        esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
