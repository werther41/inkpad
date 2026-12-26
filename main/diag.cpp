#include <algorithm>
#include <cstdio>
#include <memory>
#include <mutex>
#include <unistd.h>
#include "board/board.h"
#include "esp_app_desc.h"
#include "esp_core_dump.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "services.h"

namespace {
constexpr const char* TAG = "diag";
std::mutex s_mutex;
std::vector<TaskHandle_t> s_tasks;
uint32_t s_lowest = 0;

void note(TaskHandle_t t) {
    const uint32_t left = uxTaskGetStackHighWaterMark(t);  // bytes on ESP-IDF
    s_lowest = s_lowest ? std::min(s_lowest, left) : left;
}

bool copyDump(const char* path) {
    size_t address, size;
    if (esp_core_dump_image_get(&address, &size) != ESP_OK) return false;
    const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
    if (!p || address < p->address) return false;
    constexpr size_t kBlock = 4096;
    std::unique_ptr<uint8_t, decltype(&free)> buf(static_cast<uint8_t*>(malloc(kBlock)), free);
    FILE* f = buf ? fopen(path, "wb") : nullptr;
    if (!f) return false;
    bool ok = true;
    for (size_t at = 0; ok && at < size; at += kBlock) {
        const size_t n = std::min(kBlock, size - at);
        ok = esp_partition_read(p, address - p->address + at, buf.get(), n) == ESP_OK && fwrite(buf.get(), 1, n, f) == n;
    }
    ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
    return fclose(f) == 0 && ok;
}
}  // namespace

BootKind diag::bootKind() {
    switch (esp_reset_reason()) {
        case ESP_RST_DEEPSLEEP: return BootKind::PlannedWake;
        case ESP_RST_PANIC:
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT:
        case ESP_RST_BROWNOUT:
        case ESP_RST_CPU_LOCKUP:
        case ESP_RST_SW: return BootKind::Crash;  // we never restart on purpose
        default: return BootKind::PowerOn;
    }
}

const char* diag::bootReason() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "power on";
        case ESP_RST_DEEPSLEEP: return "woke from sleep";
        case ESP_RST_PANIC: return "CRASH: software fault";
        case ESP_RST_INT_WDT: return "CRASH: interrupt watchdog";
        case ESP_RST_TASK_WDT: return "CRASH: task watchdog";
        case ESP_RST_WDT: return "CRASH: other watchdog";
        case ESP_RST_BROWNOUT: return "CRASH: voltage dropped";
        case ESP_RST_CPU_LOCKUP: return "CRASH: processor locked up";
        case ESP_RST_SW: return "CRASH: unplanned restart";
        case ESP_RST_USB: return "reset over USB";
        default: return "other reset";
    }
}

std::string diag::stamp() {
    const time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    char b[24];
    strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", &t);
    return b;
}

void diag::log(const std::string& text) {
    ESP_LOGI(TAG, "%s", text.c_str());
    sd::append("/sd/inkpad/logs/events.log", stamp() + "  " + text + "\n");
}

void diag::saveCrashReport() {
    if (esp_core_dump_image_check() != ESP_OK) return;
    if (!sd::mount()) {
        ESP_LOGW(TAG, "crash report stays in flash until there is an SD card");
        return;
    }
    const std::string base = "/sd/inkpad/logs/crash-" + std::to_string(settings::crashCount() + 1);
    auto s = std::make_unique<esp_core_dump_summary_t>();
    std::string text = stamp() + "\ninkpad " + esp_app_get_description()->version + "\n";
    if (esp_core_dump_get_summary(s.get()) == ESP_OK) {
        char line[96];
        snprintf(line, sizeof line, "task %.16s at 0x%08lx\nbuild %.16s\nbacktrace", s->exc_task, static_cast<unsigned long>(s->exc_pc),
                 reinterpret_cast<const char*>(s->app_elf_sha256));
        text += line;
        for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 16; i++) {
            snprintf(line, sizeof line, " 0x%08lx", static_cast<unsigned long>(s->exc_bt_info.bt[i]));
            text += line;
        }
    }
    if (!sd::append(base + ".txt", text + "\n") || !copyDump((base + ".elf").c_str())) {
        ESP_LOGE(TAG, "couldn't copy the crash report; keeping it in flash");
        return;
    }
    settings::addCrash();
    esp_core_dump_image_erase();
    ESP_LOGW(TAG, "crash report saved as %s", base.c_str());
}

void diag::watchTask() {
    std::lock_guard lock(s_mutex);
    s_tasks.push_back(xTaskGetCurrentTaskHandle());
}

void diag::unwatchTask() {
    std::lock_guard lock(s_mutex);
    note(xTaskGetCurrentTaskHandle());
    std::erase(s_tasks, xTaskGetCurrentTaskHandle());
}

uint32_t diag::lowestStack() {
    std::lock_guard lock(s_mutex);
    for (auto t : s_tasks) note(t);
    return s_lowest;
}
