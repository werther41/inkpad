#include <algorithm>
#include <cstdio>
#include <ctime>
#include <mutex>
#include "board/board.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "services.h"

namespace {
constexpr const char* TAG = "soak";
constexpr const char* kLog = "/sd/inkpad/logs/stability.csv";
constexpr int64_t kRoundUs = 60LL * 1000 * 1000;
std::mutex s_mutex;
SoakRecord s_record;  // under s_mutex
volatile bool s_stop;
volatile bool s_active;
SemaphoreHandle_t s_frameDone;
volatile bool s_frameOk;

template <class F>
SoakRecord change(F f) {
    std::lock_guard lock(s_mutex);
    f(s_record);
    return s_record;
}

bool frame() {
    xSemaphoreTake(s_frameDone, 0);
    post(Msg::SoakFrame);
    for (int i = 0; i < 400 && !s_stop; i++)
        if (xSemaphoreTake(s_frameDone, pdMS_TO_TICKS(100)) == pdTRUE) return s_frameOk;
    return s_stop;  // being stopped is not a screen fault
}

void round(LeakWatch& leak) {
    bool screen = true;
    for (int i = 0; i < 3 && !s_stop; i++) screen = frame() && screen;

    const esp_err_t card = s_stop ? ESP_OK : sd::selfTest(esp_random());

    bool wifi = true;
    if (!s_stop && net::state() != Wifi::NotSetUp && net::allowed()) {
        net::start();
        wifi = (net::wait(30000, &s_stop) && net::resolves("pool.ntp.org")) || s_stop;
        net::stop();
    }
    time_t now = 0;
    const bool chips = rtc::get(&now) && power::read().ok;
    if (!now) now = time(nullptr);
    if (s_stop) return;

    vTaskDelay(pdMS_TO_TICKS(500));  // let Wi-Fi give its memory back before measuring
    const uint32_t freeNow = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    leak.sample(freeNow);
    const SoakRecord r = change([&](SoakRecord& r) {
        r.rounds++;
        r.screenErrors += !screen;
        r.sdErrors += card != ESP_OK;
        r.wifiErrors += !wifi;
        r.chipErrors += !chips;
        soakSeen(r, now);
        const uint32_t low = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
        r.minFreeInternal = r.minFreeInternal ? std::min(r.minFreeInternal, low) : low;
        r.worstLeak = std::max(r.worstLeak, leak.lost());
        const uint32_t stack = diag::lowestStack();
        r.lowestStack = r.lowestStack ? std::min(r.lowestStack, stack) : stack;
    });
    settings::saveSoak(r);
    char line[200];
    snprintf(line, sizeof line, "%s,%lu,%s,%s,%s,%s,%lu,%lu,%lu,%lu\n", diag::stamp().c_str(), static_cast<unsigned long>(r.rounds),
             screen ? "ok" : "FAIL", esp_err_to_name(card), wifi ? "ok" : "FAIL", chips ? "ok" : "FAIL", static_cast<unsigned long>(freeNow),
             static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), static_cast<unsigned long>(r.lowestStack));
    printf("round %s", line);
    sd::append(kLog, line);
}

void finish() {
    const SoakRecord r = change(soakEnd);
    settings::saveSoak(r);
    const std::string problem = soakProblem(r);
    diag::log("stability test ended after " + std::to_string(r.rounds) + " rounds: " +
              (soakVerdict(r) == SoakVerdict::Passed ? "PASSED" : problem.empty() ? "stopped early" : problem));
    net::start();
    post(Msg::Changed);
}

void task(void*) {
    diag::watchTask();
    LeakWatch leak;
    bool sleeping = false;
    while (!s_stop) {
        const int64_t start = esp_timer_get_time();
        round(leak);
        const SoakRecord r = soak::snapshot();
        if (s_stop || r.elapsed >= kSoakTargetSeconds) break;
        if (soakShouldSleep(r)) {
            sleeping = settings::saveSoak(change([](SoakRecord& r) { r.expectSleep = 1; }));
            if (sleeping) break;
        }
        while (!s_stop && esp_timer_get_time() - start < kRoundUs) vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (!sleeping) finish();
    diag::unwatchTask();
    s_active = false;
    // The main task puts the device to sleep and the test resumes on wake, unless stop() got in first.
    if (sleeping) post(Msg::SoakSleep);
    vTaskDelete(nullptr);
}

void launch() {
    s_stop = false;
    s_active = true;
    if (xTaskCreatePinnedToCore(task, "soak", 8192, nullptr, 4, nullptr, 0) != pdPASS) {
        s_active = false;
        ESP_LOGE(TAG, "no memory for the test task");
        settings::saveSoak(change(soakEnd));
    }
}
}  // namespace

void soak::init(BootKind kind) {
    s_frameDone = xSemaphoreCreateBinary();
    SoakRecord r = settings::loadSoak();
    soakOnBoot(r, kind);
    change([&](SoakRecord& s) { s = r; });
    if (!r.running) return;
    settings::saveSoak(r);
    launch();
}

SoakRecord soak::snapshot() {
    std::lock_guard lock(s_mutex);
    return s_record;
}

void soak::start() {
    if (s_active) return;
    settings::saveSoak(change([](SoakRecord& r) { soakStart(r, time(nullptr)); }));
    sd::append(kLog, "time,round,screen,sd,wifi,chips,free_internal,largest_block,free_psram,lowest_stack\n");
    diag::log("stability test started");
    launch();
}

void soak::stop(bool wait) {
    s_stop = true;
    for (int i = 0; wait && s_active && i < 150; i++) vTaskDelay(pdMS_TO_TICKS(100));
    if (!s_active && snapshot().running) finish();  // it had already handed over for a planned sleep
}

void soak::frameShown(bool ok) {
    s_frameOk = ok;
    xSemaphoreGive(s_frameDone);
}
