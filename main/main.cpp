// inkpad: starts everything, then runs the screen and buttons from one task.
#include <atomic>
#include <cmath>
#include <cstring>
#include <ctime>
#include <sys/time.h>
#include "board/board.h"
#include "cJSON.h"
#include "board/pins.h"
#include "core/app.h"
#include "driver/rtc_io.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_sleep.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "services.h"

namespace {
constexpr const char* TAG = "inkpad";
constexpr int64_t kPowerReadMs = 10 * 1000, kWifiRetryMs = 60 * 1000;
constexpr int kSoakSleepSeconds = 30;

struct Message {
    Msg kind;
    ButtonEvent button;
};
QueueHandle_t s_queue;
std::atomic<uint32_t> s_bootHold{300};

// Survive deep sleep, not power off.
RTC_DATA_ATTR uint32_t s_resumeMagic;
RTC_DATA_ATTR uint8_t s_resume[sizeof(Place)];
constexpr uint32_t kResumeMagic = 0x52534D34;

// Readings of the temperature sensor, to find out how much inkpad warms itself. Kept through standby and
// written to the USB log once it is plugged in; the oldest make room.
struct AirReading {
    uint32_t when, awake;                         // seconds
    int16_t celsius100, humidity10, warmth100;  // what the sensor feels, and how much of it is taken off
    uint8_t usb, charging;
};
constexpr int kAirReadings = 300;
RTC_DATA_ATTR AirReading s_air[kAirReadings];
RTC_DATA_ATTR float s_warmth;  // when standby began
RTC_DATA_ATTR int64_t s_sleptAt;
RTC_DATA_ATTR uint32_t s_airCount;  // ever added since they were last written out

App s_app;
Model s_model;
RefreshPolicy s_policy;
uint8_t *s_frame, *s_shown;
Screen s_shownScreen = Screen::Home;
bool s_haveShown;

int64_t nowMs() { return esp_timer_get_time() / 1000; }

void buttonTask(void*) {
    diag::watchTask();
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << pins::kUp | 1ULL << pins::kDown | 1ULL << pins::kMiddle | 1ULL << pins::kBoot;
    cfg.mode = GPIO_MODE_INPUT;
    cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&cfg);
    cfg.pin_bit_mask = 1ULL << pins::kPower;
    cfg.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_config(&cfg);
    struct {
        gpio_num_t pin;
        int pressed;
        ButtonTracker tracker;
    } buttons[] = {
        {pins::kUp, 0, {Button::Up, 0, true}},          {pins::kDown, 0, {Button::Down, 0, true}},
        {pins::kMiddle, 0, {Button::Middle, 600, false}}, {pins::kBoot, 0, {Button::Boot, 300, false}},
        {pins::kPower, 1, {Button::Power, 1000, false}},
    };
    TickType_t wake = xTaskGetTickCount();
    while (true) {
        for (auto& b : buttons) {
            if (b.pin == pins::kBoot && !b.tracker.isDown()) b.tracker.setHold(s_bootHold);
            Message m = {Msg::Button, {}};
            if (b.tracker.update(gpio_get_level(b.pin) == b.pressed, static_cast<uint32_t>(nowMs()), &m.button)) xQueueSend(s_queue, &m, 0);
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(10));
    }
}

void readClock() {
    const time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year < 126) {  // before 2026: never set
        s_model.time.clear();
        s_model.shortDate.clear();
        s_model.clockOk = false;
        s_model.now = 0;
        return;
    }
    s_model.clockOk = true;
    s_model.now = now;
    char b[40];
    const auto text = [&](const char* f) {
        strftime(b, sizeof b, f, &t);
        return std::string(b);
    };
    s_model.time = text("%I:%M %p");
    if (s_model.time[0] == '0') s_model.time.erase(0, 1);
    s_model.day = text("%A");
    s_model.date = text("%B ") + std::to_string(t.tm_mday);
    s_model.shortDate = text("%a, %b ") + std::to_string(t.tm_mday);
}

void readPower() {
    const power::Status p = power::read();
    s_model.powerChipOk = p.ok;
    if (!p.ok) return;
    s_model.battery = p.percent;
    s_model.batteryMv = p.millivolts;
    s_model.usb = p.usb;
    s_model.charging = p.charging;
    musechat::setPower(s_model.battery, p.millivolts, p.charging, p.usb);
}

// Brought up to now. Awake it goes by the time since the start, because the clock can be set meanwhile.
float warmth() {
    static Warmth w;
    static int64_t until = -1;
    if (until < 0) {
        w.degrees = s_warmth, until = 0;
        if (s_sleptAt) w.pass(static_cast<float>(time(nullptr) - s_sleptAt), false);
    }
    const int64_t now = nowMs();
    w.pass((now - until) / 1000.0f, true);
    until = now;
    return w.degrees;
}

void readAir() {
    const Climate c = climate::read();
    const float own = warmth();
    s_model.climate = c;
    s_model.climate.celsius -= own;
    if (!c.ok) return;
    s_air[s_airCount++ % kAirReadings] = {static_cast<uint32_t>(s_model.now), static_cast<uint32_t>(nowMs() / 1000), static_cast<int16_t>(std::lround(c.celsius * 100)),
                                          static_cast<int16_t>(std::lround(c.humidity * 10)), static_cast<int16_t>(std::lround(own * 100)), s_model.usb, s_model.charging};
    // Only at the second reading on USB in a row: right after plugging in, the computer isn't listening yet.
    static int onUsb = 0;
    onUsb = s_model.usb ? onUsb + 1 : 0;
    if (onUsb < 2) return;
    for (uint32_t i = s_airCount > kAirReadings ? s_airCount - kAirReadings : 0; i < s_airCount; i++) {
        const AirReading& r = s_air[i % kAirReadings];
        ESP_LOGI("air", "%lu awake %lu s, feels %.2f C, own warmth %.2f, %.1f%%, usb %d, charging %d", static_cast<unsigned long>(r.when), static_cast<unsigned long>(r.awake), r.celsius100 / 100.0,
                 r.warmth100 / 100.0, r.humidity10 / 10.0, r.usb, r.charging);
        if (i % 20 == 19) vTaskDelay(pdMS_TO_TICKS(20));
    }
    s_airCount = 0;
}

void readOthers() {
    readClock();
    // Together with the clock, so that the screen is redrawn no more often than before.
    static std::string at = "never";
    if (s_model.time != at && !s_model.rec.busy()) at = s_model.time, readAir();
    s_model.wifi = net::state();
    s_model.wifiOn = net::allowed();
    s_model.address = net::address();
    s_model.sdOk = sd::mounted();
    const work::View v = work::view();
    s_model.library = v.library;
    s_model.todos = v.todos;
    s_model.doc = v.doc;
    s_model.docFailed = v.docFailed;
    s_model.sync = v.sync;
    s_model.portal = v.portal;
    if (v.portal == Portal::Open) s_model.portalPassword = portal::password();
    s_model.sdTotalMb = v.sdTotalMb, s_model.sdFreeMb = v.sdFreeMb;
    s_model.up = nowMs();
    s_model.gemini = v.gemini;
    s_model.shelf = v.shelf;
    s_model.adding = bookpage::snapshot();
    s_model.lookingForBooks = v.lookingForBooks;
    s_model.reading = v.reading;
    const voicebox::View r = voicebox::view();
    s_model.recordings = r.recordings;
    s_model.rec = r.rec;
    s_model.playing = r.playing;
    s_model.transcribing = r.transcribing;
    if (r.recordings) s_model.sync.waiting += r.recordings->waiting();
    s_model.nav = navtest::snapshot();
    s_model.soak = soak::snapshot();
    s_model.muse = musechat::snapshot();
}

// Draws the current screen if it changed (or if forced). Returns false on a display fault.
bool draw(bool force, bool full = false) {
    Canvas c(s_frame);
    s_app.render(c, s_model);
    if (!force && s_haveShown && !memcmp(s_frame, s_shown, kFrameBytes)) return true;
    // While recording only the clock changes. The slow, flashing update waits until afterwards.
    const bool tick = s_haveShown && !full && s_app.screen() == Screen::Recording && s_shownScreen == Screen::Recording && s_model.rec.busy();
    full = full || (!tick && s_policy.needsFull(s_app.screen() != s_shownScreen));
    const esp_err_t err = epd::show(s_frame, full);
    memcpy(s_shown, s_frame, kFrameBytes);
    s_haveShown = true;
    s_shownScreen = s_app.screen();
    if (err == ESP_OK && tick) s_policy.ticked();
    else if (err == ESP_OK) s_policy.done(full);
    else s_policy.reset();
    return err == ESP_OK;
}

[[noreturn]] void deepSleep(int seconds) {
    epd::sleep();
    sd::close();  // waits for a file that is being written
    gpio_set_level(pins::kSpeakerAmp, 0);
    gpio_hold_en(pins::kSpeakerAmp);
    gpio_deep_sleep_hold_en();
    // A PWR press that is still down would wake it straight away.
    for (int i = 0; i < 200 && gpio_get_level(pins::kPower); i++) vTaskDelay(pdMS_TO_TICKS(25));
    vTaskDelay(pdMS_TO_TICKS(50));
    ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup_io(1ULL << pins::kPower, ESP_EXT1_WAKEUP_ANY_HIGH));
    if (seconds) ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(seconds * 1000000ULL));
    s_warmth = warmth(), s_sleptAt = time(nullptr);
    ESP_LOGI(TAG, "sleeping");
    esp_deep_sleep_start();
}

[[noreturn]] void standby() {
    const Place place = s_app.place();
    memcpy(s_resume, &place, sizeof place);
    s_resumeMagic = kResumeMagic;
    voicebox::stop();
    musechat::stop(true);
    portal::close();
    bookpage::close();
    work::saveBooks();
    net::stop();
    diag::log("sleep, battery " + std::to_string(s_model.battery) + "% " + std::to_string(s_model.batteryMv) + " mV");
    s_app.show(Screen::Standby);
    draw(true, true);
    deepSleep(0);
}

[[noreturn]] void powerOff(Screen last) {
    esp_task_wdt_delete(nullptr);  // waiting for the test to stop can take a while
    soak::stop(true);
    voicebox::stop();
    musechat::stop(false);
    portal::close();
    bookpage::close();
    work::saveBooks();
    net::stop();
    diag::log(last == Screen::BatteryEmpty ? "power off: battery empty" : "power off");
    s_resumeMagic = 0;
    s_app.show(last);
    readPower();
    draw(true, true);
    epd::sleep();
    sd::close();
    power::off();
    vTaskDelay(pdMS_TO_TICKS(3000));
    deepSleep(0);  // still running, so USB is keeping the power on
}

void act(Action a) {
    switch (a) {
        case Action::Sleep: standby();
        case Action::PowerOff: powerOff(Screen::PoweredOff);
        case Action::StartPortal: work::openPortal(); break;
        case Action::StopPortal: work::closePortal(); break;
        case Action::OpenNote: work::openNote(s_app.noteId(), s_model.textSize); break;
        case Action::TickTodo:
            if (!work::toggleTodo(s_app.todoLine())) s_app.say("Your todo file has changed, or already has the same todo with the other mark. Try again after a sync.");
            break;
        case Action::SyncNow:
            if (net::state() == Wifi::Failed) work::connect();  // don't wait for the next try; the sync follows once connected
            work::syncNow();
            break;
        case Action::SaveTextSize:
            s_model.textSize = s_app.textSize();
            work::saveTextSize(s_model.textSize);
            break;
        case Action::SwitchBeeps:
            s_model.beeps = !s_model.beeps;
            voicebox::setBeeps(s_model.beeps);
            work::saveBeeps(s_model.beeps);
            break;
        case Action::SwitchWifi: work::switchWifi(!net::allowed()); break;
        case Action::StartRecording: voicebox::startRecording(); break;
        case Action::KeepRecording:
            voicebox::keep(s_app.recordingId(), s_app.kind());
            work::recordingsChanged(true);
            break;
        case Action::SetKind:
            voicebox::setKind(s_app.recordingId(), s_app.kind());
            work::recordingsChanged(false);
            break;
        case Action::RetryRecording:
            voicebox::retry(s_app.recordingId());
            work::recordingsChanged(true);
            break;
        case Action::DeleteRecording:
            voicebox::remove(s_app.recordingId());
            work::recordingRemoved(s_app.recordingId());
            break;
        case Action::Play: voicebox::play(s_app.recordingId()); break;
        case Action::StopPlaying: voicebox::stopPlaying(); break;
        case Action::ListBooks: work::listBooks(); break;
        case Action::StartAdding: work::addBooks(true); break;
        case Action::StopAdding: work::addBooks(false); break;
        case Action::OpenBook: work::openBook(s_app.bookRequest(), s_model.textSize); break;
        case Action::BookMoved:
            if (!navtest::snapshot().running) work::bookMoved(s_app.bookPlace());  // the screen test must not lose anyone's place
            break;
        case Action::StartNavTest: navtest::start(); break;
        case Action::StopNavTest: navtest::stop(); break;
        case Action::StartSoak:
            musechat::stop(false);
            soak::start();
            break;
        case Action::StopSoak: soak::stop(false); break;
        case Action::RefreshCheck: work::checkCard(); break;
        case Action::MusePair: musechat::pair(); break;
        case Action::MuseConfirm: musechat::confirm(); break;
        case Action::MuseRetry: musechat::retry(); break;
        case Action::MuseClear: work::clearMuse(); break;
        case Action::StartTalking: voicebox::startTalking(); break;
        case Action::AskMuse: musechat::ask(); break;
        case Action::MuseCancel: musechat::cancel(); break;
        case Action::None: break;
    }
}

void uiTask(void*) {
    diag::watchTask();
    ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));
    int64_t lastInput = nowMs(), lastPower = nowMs(), lastWifi = nowMs();
    int lowReadings = 0;
    while (true) {
        esp_task_wdt_reset();
        readOthers();
        act(s_app.tick(s_model));
        s_bootHold = s_app.bootHoldMs();
        musechat::screenOpen(s_app.withMuse() && !navtest::snapshot().running && !soak::snapshot().running && !portal::isOpen());
        if (nowMs() - lastPower > kPowerReadMs) {
            lastPower = nowMs();
            readPower();
            // Two signs together, so a badly calibrated gauge alone can't switch it off.
            const bool low = s_model.battery >= 0 && s_model.battery <= 5 && s_model.batteryMv < 3500 && !s_model.usb;
            lowReadings = low ? lowReadings + 1 : 0;
            if (lowReadings >= 3) powerOff(Screen::BatteryEmpty);
        }
        draw(false);

        Message m;
        if (xQueueReceive(s_queue, &m, pdMS_TO_TICKS(1000)) == pdTRUE) {
            bool tested = false;
            do {  // take everything waiting, then draw once
                if (m.kind == Msg::Button && navtest::snapshot().running) {
                    lastInput = nowMs();
                    navtest::stop();
                    s_app.show(Screen::NavTest);
                } else if (m.kind == Msg::Button) {
                    lastInput = nowMs();
                    readOthers();
                    act(s_app.onButton(m.button, s_model));
                } else if (m.kind == Msg::TestButton) {
                    readOthers();
                    const Action a = s_app.onButton(m.button, s_model);
                    if (a == Action::OpenNote || a == Action::RefreshCheck || a == Action::OpenBook || a == Action::ListBooks) act(a);  // the rest would change something
                    tested = true;
                } else if (m.kind == Msg::SoakFrame) {
                    readOthers();
                    soak::frameShown(draw(true));
                } else if (m.kind == Msg::SoakSleep && soak::snapshot().running) {
                    if (s_app.screen() != Screen::PowerMenu) s_app.show(Screen::Soak);
                    net::stop();
                    deepSleep(kSoakSleepSeconds);
                }
            } while (xQueueReceive(s_queue, &m, 0) == pdTRUE);
            if (tested) {
                readOthers();
                draw(false);
                navtest::answered(s_app.screen());
            }
        }
        if (s_model.nav.running && !navtest::snapshot().running) s_app.show(Screen::NavTest);  // it just finished

        if (portal::saved()) {
            work::settingsChanged();
            s_model.wifiName = settings::wifiName();
            musechat::refresh();
            lastInput = lastWifi = nowMs();
        }
        const bool testing = soak::snapshot().running;
        if (testing || musechat::snapshot().pairing() || net::state() != Wifi::Failed) lastWifi = nowMs();
        else if (nowMs() - lastWifi > kWifiRetryMs) {
            lastWifi = nowMs();
            work::connect();
        }
        s_model.soak = soak::snapshot();
        if (bookpage::used()) lastInput = nowMs();
        const uint32_t limit = s_app.idleLimitMs(s_model);
        if (!limit) lastInput = nowMs();
        else if (nowMs() - lastInput > limit) {
            if (!portal::isOpen()) standby();
            act(Action::StopPortal);
            lastInput = nowMs();
        }
    }
}
}  // namespace

bool post(Msg kind, ButtonEvent e) {
    const Message m = {kind, e};
    return s_queue && xQueueSend(s_queue, &m, 0) == pdTRUE;
}

// JSON is made of very many small blocks. Internal memory is scarce, so they go to external memory.
void* jsonAlloc(size_t n) { return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT); }

extern "C" void app_main() {
    cJSON_Hooks hooks = {jsonAlloc, heap_caps_free};
    cJSON_InitHooks(&hooks);
    // Pins left over from deep sleep.
    gpio_deep_sleep_hold_dis();
    gpio_config_t amp = {};
    amp.pin_bit_mask = 1ULL << pins::kSpeakerAmp;
    amp.mode = GPIO_MODE_OUTPUT;
    gpio_config(&amp);
    gpio_set_level(pins::kSpeakerAmp, 0);
    gpio_hold_dis(pins::kSpeakerAmp);
    rtc_gpio_deinit(pins::kPower);

    const BootKind boot = diag::bootKind();
    ESP_LOGI(TAG, "inkpad %s, %s", esp_app_get_description()->version, diag::bootReason());
    s_queue = xQueueCreate(32, sizeof(Message));
    settings::init();
    settings::applyTimeZone();

    // A missing chip or card must not stop the rest from working.
    if (i2c::init() != ESP_OK) ESP_LOGE(TAG, "I2C bus failed");
    power::init();
    vTaskDelay(pdMS_TO_TICKS(20));  // screen power settles
    rtc::init();
    timeval tv = {};
    if (rtc::get(&tv.tv_sec)) settimeofday(&tv, nullptr);
    if (epd::init() != ESP_OK) ESP_LOGE(TAG, "screen failed to start");
    sd::mount();
    diag::saveCrashReport();
    diag::log(std::string("start: ") + diag::bootReason() + ", free memory " +
              std::to_string(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) + " internal, " +
              std::to_string(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)) + " external");

    s_frame = static_cast<uint8_t*>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_SPIRAM));
    s_shown = static_cast<uint8_t*>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_SPIRAM));
    ESP_ERROR_CHECK(s_frame && s_shown ? ESP_OK : ESP_ERR_NO_MEM);
    s_model.version = esp_app_get_description()->version;
    s_model.crashReports = settings::crashCount();
    s_model.wifiName = settings::wifiName();
    s_model.portalName = portal::kName;
    s_model.textSize = settings::textSize();
    s_model.beeps = settings::beeps();
    musechat::setTextSize(s_model.textSize);
    readPower();

    net::init();
    voicebox::init(s_model.beeps);
    work::init();
    musechat::refresh();
    soak::init(boot);
    if (soak::snapshot().running) s_app.show(Screen::Soak);
    else {
        if (boot == BootKind::PlannedWake && s_resumeMagic == kResumeMagic) {
            Place place;
            memcpy(&place, s_resume, sizeof place);
            s_app.restore(place);
            if (s_app.screen() == Screen::Note) work::openNote(s_app.noteId(), s_model.textSize);
        }
        net::start();
    }
    if (s_app.screen() == Screen::Check) act(Action::RefreshCheck);

    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(buttonTask, "buttons", 4096, nullptr, 10, nullptr, 1) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(uiTask, "ui", 10240, nullptr, 5, nullptr, 1) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    esp_ota_mark_app_valid_cancel_rollback();
}
