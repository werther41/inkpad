// Presses random buttons and measures how long each answer takes. The main task ignores whatever would change
// something: ticks, settings, Muse, sleep and power off.
#include <mutex>
#include "board/board.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "services.h"

namespace {
constexpr int kPresses = 5000, kStuckMs = 10000;
constexpr int64_t kSyncEveryUs = 45LL * 1000 * 1000;
std::mutex s_mutex;
NavTest s_state;
Screen s_screen;
SemaphoreHandle_t s_answered;
volatile bool s_stop;

void task(void*) {
    diag::watchTask();
    const int syncs = work::view().syncs;
    int64_t lastSync = 0;
    uint32_t low = UINT32_MAX;
    for (int i = 0; i < kPresses && !s_stop; i++) {
        if (esp_timer_get_time() - lastSync > kSyncEveryUs) {
            lastSync = esp_timer_get_time();
            work::syncNow();
        }
        const uint32_t r = esp_random() % 100;
        const ButtonEvent e = r < 26 ? ButtonEvent{Button::Down, Press::Tap} : r < 44 ? ButtonEvent{Button::Up, Press::Tap}
                            : r < 47 ? ButtonEvent{Button::Boot, Press::Tap} : r < 50 ? ButtonEvent{Button::Power, Press::Hold}
                            : r < 82 ? ButtonEvent{Button::Middle, Press::Tap} : ButtonEvent{Button::Middle, Press::Hold};
        xSemaphoreTake(s_answered, 0);
        const int64_t start = esp_timer_get_time();
        while (!post(Msg::TestButton, e) && !s_stop) vTaskDelay(pdMS_TO_TICKS(20));
        bool stuck = false;
        while (!s_stop && xSemaphoreTake(s_answered, pdMS_TO_TICKS(500)) != pdTRUE) {
            if (stuck || esp_timer_get_time() - start < kStuckMs * 1000LL) continue;
            stuck = true;
            std::lock_guard lock(s_mutex);
            s_state.stuck++;
            s_state.stuckOn = screenName(s_screen);
        }
        const int ms = static_cast<int>((esp_timer_get_time() - start) / 1000);
        low = std::min<uint32_t>(low, heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        std::lock_guard lock(s_mutex);
        s_state.presses = i + 1;
        if (!s_stop) s_state.slowestMs = std::max(s_state.slowestMs, ms);
        s_state.syncs = work::view().syncs - syncs;
    }
    NavTest t;
    {
        std::lock_guard lock(s_mutex);
        s_state.running = false;
        t = s_state;
    }
    diag::log("screen test: " + std::to_string(t.presses) + " presses, slowest " + std::to_string(t.slowestMs) + " ms, stuck " + std::to_string(t.stuck) +
              (t.stuck ? " on " + t.stuckOn : "") + ", " + std::to_string(t.syncs) + " syncs, internal memory " + std::to_string(low / 1024) +
              " KB lowest, stack left " + std::to_string(diag::lowestStack()));
    diag::unwatchTask();
    post(Msg::Changed);
    vTaskDelete(nullptr);
}
}  // namespace

void navtest::start() {
    std::lock_guard lock(s_mutex);
    if (s_state.running) return;
    if (!s_answered) s_answered = xSemaphoreCreateBinary();
    s_stop = false;
    s_state = {};
    s_state.running = true;
    s_state.target = kPresses;
    if (!s_answered || xTaskCreatePinnedToCore(task, "navtest", 6144, nullptr, 4, nullptr, 0) != pdPASS) s_state.running = false;
}

void navtest::stop() { s_stop = true; }

NavTest navtest::snapshot() {
    std::lock_guard lock(s_mutex);
    return s_state;
}

void navtest::answered(Screen s) {
    {
        std::lock_guard lock(s_mutex);
        s_screen = s;
    }
    if (s_answered) xSemaphoreGive(s_answered);
}
