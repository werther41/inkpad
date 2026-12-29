// Recording and playback, and the list of recordings on the SD card. One "audio" task owns the sound chip.
#include <algorithm>
#include <atomic>
#include <mutex>
#include "board/board.h"
#include "board/pins.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "services.h"
#include "voice/wav.h"

namespace {
constexpr const char* TAG = "voice";
const std::string kFolder = "/sd/inkpad/recordings", kIndex = kFolder + "/index.json";
constexpr size_t kRing = 256 * 1024;   // 8 seconds, for when the card is slow
constexpr size_t kPiece = 64 * 1024;   // written every 2 seconds
constexpr int64_t kClockSet = 1600000000;

enum class Job : uint8_t { Record, Talk, Play };
struct Item {
    Job job;
    int64_t id;
};
QueueHandle_t s_queue;

std::mutex s_mutex;  // for what follows; never held while waiting for the card
voice::Recordings s_list;
std::shared_ptr<const voice::Recordings> s_shown;
RecorderState s_rec;
int64_t s_playing, s_working, s_asking;
bool s_loaded;

std::mutex s_files;  // one at a time writes the list
std::atomic<bool> s_stop{false}, s_stopPlaying{false}, s_beeps{true};

// Call with s_mutex held.
void changed() { s_shown = std::make_shared<const voice::Recordings>(s_list); }

bool save() {
    std::lock_guard files(s_files);
    std::string s;
    {
        std::lock_guard lock(s_mutex);
        if (!s_loaded) return false;  // never replace a list that wasn't read
        s = s_list.pack();
    }
    return !s.empty() && sd::write(kIndex, s);
}

void show(RecorderState::Phase p, int seconds = 0, const std::string& error = "", int64_t id = 0) {
    {
        std::lock_guard lock(s_mutex);
        s_rec = {p, seconds, id, error};
    }
    post(Msg::Changed);
}

void beep(int hz) {
    if (!s_beeps) return;
    auto* tone = static_cast<int16_t*>(heap_caps_malloc(voice::kRate / 5, MALLOC_CAP_DEFAULT));
    if (!tone) return;
    const size_t n = voice::beep(tone, voice::kRate / 10, hz, 80);
    audio::speaker(true);
    audio::write(tone, n);
    audio::speaker(false);
    free(tone);
}

// The microphone task only moves samples to memory, so nothing is lost while the card is busy.
struct Mic {
    StreamBufferHandle_t ring;
    int limit = voice::kMaxSeconds;
    std::atomic<bool> stop{false}, ended{false};
    std::atomic<int> lost{0}, peak{0};
    std::atomic<bool> fault{false};
};

bool released(int& up, int ms) {  // BOOT is read here too: a lost message must not leave the microphone on
    up = gpio_get_level(pins::kBoot) ? up + ms : 0;
    return up >= 60;
}

void micTask(void* p) {
    Mic& m = *static_cast<Mic*>(p);
    auto* buf = static_cast<int16_t*>(heap_caps_malloc(1024, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    int up = 0;
    int64_t samples = 0;
    int skip = voice::kRate / 10;  // the chip needs a moment to settle
    while (buf && !m.stop && samples < static_cast<int64_t>(m.limit) * voice::kRate) {
        const size_t n = audio::read(buf, 512);
        if (!n) {
            m.fault = true;
            break;
        }
        if (skip > 0) {
            skip -= n;
            continue;
        }
        int peak = m.peak;
        for (size_t i = 0; i < n; i++) peak = std::max(peak, std::abs(static_cast<int>(buf[i])));
        m.peak = peak;
        // All or nothing, so that samples never end up split.
        if (xStreamBufferSpacesAvailable(m.ring) >= n * 2) xStreamBufferSend(m.ring, buf, n * 2, 0);
        else m.lost += static_cast<int>(n);
        samples += n;
        if (released(up, static_cast<int>(n * 1000 / voice::kRate))) break;
    }
    if (!buf) m.fault = true;
    free(buf);
    m.ended = true;
    vTaskDelete(nullptr);
}

void record(bool talk) {
    int total = 0, space = 0;
    if (!sd::mount()) return show(RecorderState::Failed, 0, "No SD card found. Turn inkpad off, insert one, then turn it on.");
    if (sd::space(&total, &space) && space < 20) return show(RecorderState::Failed, 0, "The SD card is full.");
    int64_t id = time(nullptr);
    const int64_t when = id > kClockSet ? id : 0;
    {
        std::lock_guard lock(s_mutex);
        if (talk) {
            id = 1;
        } else if (!s_loaded) {
            s_rec = {RecorderState::Failed, 0, 0, "inkpad is still reading the SD card. Try again in a moment."};
            id = 0;
        } else if (!s_list.list.empty()) {
            id = when ? std::max(id, s_list.list[0].id + 1) : s_list.list[0].id + 1;
        } else if (!when) id = 1;
    }
    if (!id) return post(Msg::Changed), void();
    const std::string path = talk ? voicebox::kTalkFile : kFolder + "/" + std::to_string(id) + ".wav";
    auto* piece = static_cast<uint8_t*>(heap_caps_malloc(kPiece, MALLOC_CAP_SPIRAM));
    Mic mic;
    if (talk) mic.limit = voice::kMaxTalkSeconds;
    mic.ring = xStreamBufferCreateWithCaps(kRing, 1, MALLOC_CAP_SPIRAM);
    const auto finish = [&] {
        if (mic.ring) vStreamBufferDeleteWithCaps(mic.ring);
        free(piece);
    };
    if (!piece || !mic.ring || audio::open() != ESP_OK) {
        finish();
        return show(RecorderState::Failed, 0, "The microphone didn't start. Turn inkpad off and on, then try again.");
    }
    beep(880);
    bool written = sd::write(path, voice::wavHeader(0));
    if (!written || xTaskCreatePinnedToCore(micTask, "mic", 4096, &mic, 10, nullptr, 1) != pdPASS) {
        audio::close();
        finish();
        sd::remove(path);
        return show(RecorderState::Failed, 0, written ? "Not enough memory. Turn inkpad off and on, then try again." : "Couldn't write to the SD card.");
    }
    {
        std::lock_guard lock(s_mutex);
        s_rec.phase = RecorderState::Running;
    }
    size_t held = 0, bytes = 0;
    while (true) {
        const bool last = mic.ended;  // read before emptying the buffer
        const size_t n = xStreamBufferReceive(mic.ring, piece + held, kPiece - held, last ? 0 : pdMS_TO_TICKS(100));
        held += n;
        if (s_stop) mic.stop = true;
        if (held == kPiece || (last && !n && held)) {
            if (written && !sd::appendData(path, piece, held)) written = false, mic.stop = true;
            if (written) bytes += held;
            held = 0;
        }
        const int seconds = static_cast<int>((bytes + held) / voice::kBytesPerSecond);
        bool tell = false;
        {
            std::lock_guard lock(s_mutex);
            tell = shownSeconds(seconds) != shownSeconds(s_rec.seconds);
            s_rec.seconds = seconds;
        }
        if (tell) post(Msg::Changed);
        if (last && !n) break;
    }
    beep(660);
    audio::close();
    finish();
    const int seconds = static_cast<int>(bytes / voice::kBytesPerSecond);
    // Levels only, never what was said.
    diag::log("recording: " + std::to_string(bytes * 10 / voice::kBytesPerSecond) + " tenths of a second, loudest " + std::to_string(mic.peak * 100 / 32768) +
              "%, samples lost " + std::to_string(mic.lost) + (mic.fault ? ", microphone fault" : "") + (written ? "" : ", card fault"));
    if (bytes < static_cast<size_t>(voice::kBytesPerSecond) * 7 / 10) {
        sd::remove(path);
        return show(RecorderState::Failed, 0, mic.fault ? "The microphone stopped working. Turn inkpad off and on, then try again." : !written ? "Couldn't write to the SD card."
                                              : "That was too short. Hold BOOT until you have finished talking.");
    }
    sd::overwrite(path, 0, voice::wavHeader(bytes));
    if (talk) {
        if (written) return show(RecorderState::Done, seconds, "", id);
        sd::remove(path);  // never send half a question
        return show(RecorderState::Failed, 0, "The SD card stopped working or is full.");
    }
    voice::Recording r;
    r.id = id, r.when = when, r.seconds = seconds;
    {
        std::lock_guard lock(s_mutex);
        s_list.list.insert(s_list.list.begin(), r);
        s_asking = id;
        changed();
    }
    save();
    if (!written) {
        voicebox::keep(id, voice::Kind::Note);
        return show(RecorderState::Failed, 0, "The SD card stopped working or is full. The first " + std::to_string(seconds) + " seconds were saved as a note.");
    }
    show(RecorderState::Done, seconds, "", id);
}

void play(int64_t id) {
    const std::string path = kFolder + "/" + std::to_string(id) + ".wav";
    auto* piece = static_cast<int16_t*>(heap_caps_malloc(16 * 1024, MALLOC_CAP_SPIRAM));
    if (piece && !s_stopPlaying && audio::open() == ESP_OK) {
        audio::speaker(true);
        size_t at = voice::kWavHeader, n;
        while (!s_stopPlaying && !s_stop && (n = sd::readAt(path, at, piece, 16 * 1024)) > 1) {
            at += n;
            for (size_t i = 0; i < n / 2 && !s_stopPlaying; i += 1024)
                if (audio::write(piece + i, std::min<size_t>(1024, n / 2 - i)) != ESP_OK) s_stopPlaying = true;
        }
        audio::speaker(false);
        audio::close();
    }
    free(piece);
    {
        std::lock_guard lock(s_mutex);
        s_playing = 0;
    }
    post(Msg::Changed);
}

void audioTask(void*) {
    diag::watchTask();
    Item i;
    while (true) {
        if (xQueueReceive(s_queue, &i, portMAX_DELAY) != pdTRUE) continue;
        if (i.job != Job::Play) record(i.job == Job::Talk);
        else play(i.id);
    }
}

template <class F>
bool edit(int64_t id, F f) {
    {
        std::lock_guard lock(s_mutex);
        voice::Recording* r = s_list.find(id);
        if (!r) return false;
        f(*r);
        changed();
    }
    post(Msg::Changed);
    return true;
}

class Shelf : public voice::Host {
public:
    Shelf(const std::function<bool()>& c, const std::function<bool(const std::string&)>& t) : cancelled_(c), todo_(t) {}
    bool cancelled() override { return cancelled_(); }
    std::vector<voice::Recording> waiting() override {
        std::lock_guard lock(s_mutex);
        std::vector<voice::Recording> out;
        for (auto r = s_list.list.rbegin(); r != s_list.list.rend(); ++r)
            if (r->stage != voice::Stage::Saved && r->id != s_asking) out.push_back(*r);
        return out;
    }
    void working(int64_t id) override {
        {
            std::lock_guard lock(s_mutex);
            s_working = id;
        }
        post(Msg::Changed);
    }
    bool update(const voice::Recording& r) override {
        bool same = false;
        const bool there = edit(r.id, [&](voice::Recording& mine) {
            same = mine.kind == r.kind;
            if (same) mine = r;
        });
        return there && same && save();
    }
    bool todoContent(const std::string& c) override { return todo_(c); }

private:
    const std::function<bool()>& cancelled_;
    const std::function<bool(const std::string&)>& todo_;
};
}  // namespace

void voicebox::init(bool beeps) {
    s_beeps = beeps;
    s_queue = xQueueCreate(4, sizeof(Item));
    ESP_ERROR_CHECK(s_queue ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(audioTask, "audio", 6144, nullptr, 6, nullptr, 1) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}

void voicebox::load() {
    std::vector<std::pair<std::string, int64_t>> files;
    if (!sd::list(kFolder, files)) return;
    std::vector<std::pair<int64_t, int64_t>> audio;
    bool hadIndex = false;
    for (const auto& [name, size] : files) {
        hadIndex |= name.compare(0, 10, "index.json") == 0;
        char* end;
        const long long id = strtoll(name.c_str(), &end, 10);
        if (id <= 0 || strcasecmp(end, ".wav")) continue;
        if (size < static_cast<int64_t>(voice::kWavHeader) + voice::kBytesPerSecond / 2) sd::remove(kFolder + "/" + name);  // the power went as it began
        else audio.push_back({id, size});
    }
    std::string s;
    voice::Recordings list;
    const bool readable = sd::read(kIndex, s) && voice::Recordings::unpack(s, list);
    if (hadIndex && s.empty()) return;  // the card failed just now. Don't mistake that for an empty list.
    const bool dirty = list.adopt(audio, readable);
    const time_t now = time(nullptr);
    const auto old = now > kClockSet ? list.expired(now) : std::vector<int64_t>();
    {
        std::lock_guard lock(s_mutex);
        s_list = std::move(list);
        s_loaded = true;
        changed();
    }
    if (dirty) save();
    for (int64_t id : old) remove(id), forget(id);
    post(Msg::Changed);
}

voicebox::View voicebox::view() {
    std::lock_guard lock(s_mutex);
    return {s_shown, s_rec, s_playing, s_working};
}

namespace {
void start(Job job) {
    s_stopPlaying = true;
    {
        std::lock_guard lock(s_mutex);
        if (s_rec.busy()) return;
        s_rec = {RecorderState::Starting, 0, 0, ""};
        s_asking = 0;
    }
    const Item i = {job, 0};
    if (xQueueSend(s_queue, &i, 0) != pdTRUE) show(RecorderState::Failed, 0, "inkpad is busy. Try again.");
}
}  // namespace
void voicebox::startRecording() { start(Job::Record); }
void voicebox::startTalking() { start(Job::Talk); }

void voicebox::keep(int64_t id, voice::Kind k) {
    edit(id, [&](voice::Recording& r) {
        if (r.stage == voice::Stage::Waiting) r.kind = k;
        if (s_asking == id) s_asking = 0;
    });
}

void voicebox::setKind(int64_t id, voice::Kind k) {
    edit(id, [&](voice::Recording& r) {
        if (r.stage != voice::Stage::Waiting || s_working == id) return;
        r.kind = k;
        r.failed = false;  // "no todos were heard" says nothing about a note
        r.error.clear();
    });
}

void voicebox::retry(int64_t id) {
    edit(id, [](voice::Recording& r) { r.failed = false, r.tries = 0, r.error.clear(); });
}

void voicebox::remove(int64_t id) {
    {
        std::lock_guard lock(s_mutex);
        if (s_playing == id) s_stopPlaying = true;
        if (s_asking == id) s_asking = 0;
        std::erase_if(s_list.list, [&](const voice::Recording& r) { return r.id == id; });
        changed();
    }
    post(Msg::Changed);
}

void voicebox::forget(int64_t id) {
    sd::remove(kFolder + "/" + std::to_string(id) + ".wav");
    save();
}

void voicebox::saveList() { save(); }

void voicebox::play(int64_t id) {
    {
        std::lock_guard lock(s_mutex);
        if (s_playing || s_rec.busy()) return;
        s_playing = id;
        s_stopPlaying = false;
    }
    const Item i = {Job::Play, id};
    if (xQueueSend(s_queue, &i, 0) != pdTRUE) {
        std::lock_guard lock(s_mutex);
        s_playing = 0;
    }
}

void voicebox::stopPlaying() { s_stopPlaying = true; }
void voicebox::setBeeps(bool on) { s_beeps = on; }

void voicebox::stop() {
    s_stop = s_stopPlaying = true;
    for (int i = 0; i < 100; i++) {
        const View v = view();
        if (!v.rec.busy() && !v.playing) return;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

std::string voicebox::audioFile(int64_t id) { return kFolder + "/" + std::to_string(id) + ".wav"; }

voice::Recording voicebox::forMuse() {
    std::lock_guard lock(s_mutex);
    for (auto r = s_list.list.rbegin(); r != s_list.list.rend(); ++r)
        if (r->forMuse() && r->id != s_asking) return *r;
    return {};
}

void voicebox::sentToMuse(int64_t id) {
    edit(id, [](voice::Recording& r) { r.kind = voice::Kind::Muse, r.stage = voice::Stage::Saved, r.error.clear(); });
}

int64_t voicebox::audioBytes(int64_t id) { return std::max<int64_t>(0, sd::size(kFolder + "/" + std::to_string(id) + ".wav") - static_cast<int64_t>(voice::kWavHeader)); }
size_t voicebox::readAudio(int64_t id, size_t offset, void* data, size_t size) {
    return sd::readAt(kFolder + "/" + std::to_string(id) + ".wav", voice::kWavHeader + offset, data, size);
}

bool voicebox::anyWaiting() {
    std::lock_guard lock(s_mutex);
    return std::any_of(s_list.list.begin(), s_list.list.end(), [](const voice::Recording& r) { return r.stage != voice::Stage::Saved && !r.failed && !r.forMuse() && r.id != s_asking; });
}

int voicebox::send(const voice::Config& c, voice::Cloud& cloud, notes::Api& api, const std::function<bool()>& cancelled,
                   const std::function<bool(const std::string&)>& todoContent) {
    Shelf shelf(cancelled, todoContent);
    return voice::process(c, cloud, api, shelf);
}
