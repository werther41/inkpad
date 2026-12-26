// The Muse connection test: one background task at a time, so the screen never waits for the network.
#include <algorithm>
#include <mutex>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "services.h"
#include "muse_parts.h"

namespace {
constexpr const char* TAG = "muse";
constexpr const char* kMessage = "This is a connection test from my inkpad. Please answer with one short sentence.";
std::mutex s_mutex;
MuseState s_state;  // under s_mutex
std::atomic<bool> s_active{false}, s_cancel{false}, s_saving{false};

void set(const MuseState& m) {
    {
        std::lock_guard lock(s_mutex);
        s_state = m;
    }
    post(Msg::Changed);
}

void note(MusePhase phase, const std::string& text) {
    if (s_cancel) return;  // keep showing "Stopping"
    MuseState m;
    m.phase = phase;
    m.note = text;
    set(m);
}

MusePhase resting() {
    if (settings::museToken().empty()) return MusePhase::NoToken;
    muse::Tokens t;
    return settings::loadMuse(t) ? MusePhase::Ready : MusePhase::NotPaired;
}

int freeKb() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024; }

void pairTask(void*) {
    diag::watchTask();
    net::stop();
    const int before = freeKb();
    const std::string error = musetest::runPairing(settings::museToken(), s_cancel, note);
    diag::log("muse pairing: " + std::string(s_cancel ? "cancelled" : error.empty() ? "connected" : error) + ", internal memory " +
              std::to_string(before) + " KB before, " + std::to_string(freeKb()) + " KB after, stack left " +
              std::to_string(uxTaskGetStackHighWaterMark(nullptr)));
    net::start();
    MuseState m;
    m.phase = resting();
    if (!s_cancel) m.note = error;
    diag::unwatchTask();
    s_active = false;
    set(m);
    vTaskDelete(nullptr);
}

void askTask(void*) {
    diag::watchTask();
    MuseState m;
    musetest::Answer a;
    note(MusePhase::Saving, "Waiting for Wi-Fi…");
    if (net::state() != Wifi::Connected && net::state() != Wifi::Connecting) net::start();
    for (int i = 0; i < 30 && !s_cancel && net::state() != Wifi::Failed && !net::wait(1000, nullptr); i++) {}
    if (net::state() != Wifi::Connected) {
        a.error = settings::wifiName().empty() ? "Set up Wi-Fi first." : "Couldn't connect to Wi-Fi.";
    } else {
        m.freeBeforeKb = freeKb();
        const int64_t start = esp_timer_get_time();
        a = musetest::ask(kMessage, s_cancel, s_saving, note);
        m.seconds = static_cast<int>((esp_timer_get_time() - start) / 1000000);
        m.freeLowKb = a.freeLowKb;
    }
    // The words themselves are private and stay out of the log.
    diag::log("muse test: " + std::string(s_cancel ? "cancelled" : a.error.empty() ? "answered" : a.error) + ", " + std::to_string(m.seconds) +
              " s, internal memory " + std::to_string(m.freeBeforeKb) + " KB before, " + std::to_string(m.freeLowKb) + " KB lowest, " +
              std::to_string(freeKb()) + " KB after, stack left " + std::to_string(uxTaskGetStackHighWaterMark(nullptr)));
    if (s_cancel) m = {};
    m.phase = resting();
    if (!s_cancel && a.error.empty()) {
        m.phase = MusePhase::Answered;
        m.reply = a.text;
    } else if (!s_cancel) {
        m.note = a.error;
        if (a.pairAgain && m.phase == MusePhase::Ready) m.phase = MusePhase::NotPaired;
    }
    diag::unwatchTask();
    s_active = false;
    set(m);
    vTaskDelete(nullptr);
}

void launch(TaskFunction_t task) {
    if (s_active.exchange(true)) return;
    if (!net::allowed()) {
        s_active = false;
        MuseState m;
        m.phase = resting();
        m.note = "Wi-Fi is off. Turn it on in Setup first.";
        return set(m);
    }
    s_cancel = false;
    note(task == pairTask ? MusePhase::Pairing : MusePhase::Saving, "Starting…");
    if (xTaskCreatePinnedToCore(task, "muse", 12288, nullptr, 4, nullptr, 0) == pdPASS) return;
    ESP_LOGE(TAG, "no memory for the task");
    s_active = false;
    MuseState m;
    m.phase = resting();
    m.note = "Not enough memory. Turn inkpad off and on, then try again.";
    set(m);
}
}  // namespace

void musetest::refresh() {
    if (s_active) return;
    MuseState m;
    m.phase = resting();
    set(m);
}

MuseState musetest::snapshot() {
    std::lock_guard lock(s_mutex);
    return s_state;
}

void musetest::pair() { launch(pairTask); }
void musetest::test() { launch(askTask); }
void musetest::confirm() { pressConfirm(); }

void musetest::cancel() {
    if (!s_active) return;
    s_cancel = true;
    std::lock_guard lock(s_mutex);
    if (!s_state.busy()) return;  // it just finished
    s_state = {};
    s_state.phase = MusePhase::Stopping;
}

void musetest::stop(bool forSleep) {
    cancel();
    // Network waits end within 15 s. Sleep gives up after 2 s, unless a sign-in is being saved.
    for (int i = 0; i < 500 && s_active && (!forSleep || s_saving || i < 40); i++) {
        esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
