#include "board/board.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "board/pins.h"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

namespace {
constexpr const char* TAG = "sd";
std::recursive_mutex s_mutex;
sdmmc_card_t* s_card;
std::atomic<bool> s_mounted{false};
bool s_closed;
using Lock = std::lock_guard<std::recursive_mutex>;

bool writeAll(FILE* f, const void* p, size_t n) {
    const bool ok = fwrite(p, 1, n, f) == n && fflush(f) == 0 && fsync(fileno(f)) == 0;
    return fclose(f) == 0 && ok;
}
}  // namespace

bool sd::mount() {
    Lock lock(s_mutex);
    if (s_card) return true;
    if (s_closed) return false;
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk = pins::kSdClk;
    slot.cmd = pins::kSdCmd;
    slot.d0 = pins::kSdD0;
    slot.d1 = pins::kSdD1;
    slot.d2 = pins::kSdD2;
    slot.d3 = pins::kSdD3;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    esp_vfs_fat_sdmmc_mount_config_t cfg = {};
    cfg.format_if_mount_failed = false;  // never erase the user's card
    cfg.max_files = 6;
    const esp_err_t err = esp_vfs_fat_sdmmc_mount(kRoot, &host, &slot, &cfg, &s_card);
    if (err != ESP_OK) {
        s_card = nullptr;
        ESP_LOGW(TAG, "no usable card: %s", esp_err_to_name(err));
        return false;
    }
    mkdir("/sd/inkpad", 0775);
    mkdir("/sd/inkpad/logs", 0775);
    mkdir("/sd/inkpad/notes", 0775);
    mkdir("/sd/inkpad/recordings", 0775);
    mkdir("/sd/books", 0775);
    s_mounted = true;
    return true;
}

void sd::unmount() {
    Lock lock(s_mutex);
    if (s_card) esp_vfs_fat_sdcard_unmount(kRoot, s_card);
    s_card = nullptr;
    s_mounted = false;
}

void sd::close() {
    Lock lock(s_mutex);
    s_closed = true;
    unmount();
}

bool sd::mounted() { return s_mounted; }

bool sd::read(const std::string& path, std::string& out) {
    Lock lock(s_mutex);
    out.clear();
    if (!mount()) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) f = fopen((path + ".tmp").c_str(), "rb");  // the power went between removing the old file and renaming the new one
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    rewind(f);
    bool ok = size >= 0 && size <= 4 * 1024 * 1024;
    if (ok) {
        out.resize(size);
        ok = fread(out.data(), 1, size, f) == static_cast<size_t>(size);
    }
    fclose(f);
    if (!ok) out.clear();
    return ok;
}

bool sd::write(const std::string& path, const std::string& data) {
    Lock lock(s_mutex);
    if (!mount()) return false;
    const std::string temporary = path + ".tmp";
    FILE* f = fopen(temporary.c_str(), "wb");
    if (!f || !writeAll(f, data.data(), data.size())) {
        ESP_LOGW(TAG, "write failed, will look for the card again");
        unmount();
        return false;
    }
    unlink(path.c_str());
    return ::rename(temporary.c_str(), path.c_str()) == 0;
}

bool sd::remove(const std::string& path) {
    Lock lock(s_mutex);
    if (!mount()) return false;
    struct stat st;
    return unlink(path.c_str()) == 0 || stat(path.c_str(), &st) != 0;
}

bool sd::rename(const std::string& from, const std::string& to) {
    Lock lock(s_mutex);
    return size(from) >= 0 && remove(to) && ::rename(from.c_str(), to.c_str()) == 0;
}

int64_t sd::size(const std::string& path) {
    Lock lock(s_mutex);
    struct stat st;
    return mount() && stat(path.c_str(), &st) == 0 ? st.st_size : -1;
}

size_t sd::readAt(const std::string& path, size_t offset, void* data, size_t size) {
    Lock lock(s_mutex);
    FILE* f = mount() ? fopen(path.c_str(), "rb") : nullptr;
    if (!f) return 0;
    setvbuf(f, nullptr, _IONBF, 0);
    const size_t n = fseek(f, static_cast<long>(offset), SEEK_SET) == 0 ? fread(data, 1, size, f) : 0;
    fclose(f);
    return n;
}

bool sd::overwrite(const std::string& path, size_t offset, const std::string& data) {
    Lock lock(s_mutex);
    FILE* f = mount() ? fopen(path.c_str(), "r+b") : nullptr;
    if (!f) return false;
    if (fseek(f, static_cast<long>(offset), SEEK_SET) == 0) return writeAll(f, data.data(), data.size());
    fclose(f);
    return false;
}

bool sd::list(const std::string& folder, std::vector<std::pair<std::string, int64_t>>& files) {
    Lock lock(s_mutex);
    files.clear();
    DIR* d = mount() ? opendir(folder.c_str()) : nullptr;
    if (!d) return false;
    while (const dirent* e = readdir(d)) {
        struct stat st;
        if (e->d_type != DT_DIR && stat((folder + "/" + e->d_name).c_str(), &st) == 0) files.push_back({e->d_name, st.st_size});
    }
    closedir(d);
    return true;
}

static void walk(const std::string& folder, const std::string& below, int depth, std::vector<std::pair<std::string, int64_t>>& files) {
    DIR* d = opendir((folder + "/" + below).c_str());
    if (!d) return;
    std::vector<std::string> folders;
    while (const dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' || files.size() >= 3000) continue;
        const std::string path = below + e->d_name;
        struct stat st;
        if (e->d_type == DT_DIR) folders.push_back(path + "/");
        else if (stat((folder + "/" + path).c_str(), &st) == 0) files.push_back({path, st.st_size});
    }
    closedir(d);
    if (depth > 1)
        for (const auto& f : folders) walk(folder, f, depth - 1, files);
}

bool sd::tree(const std::string& folder, int depth, std::vector<std::pair<std::string, int64_t>>& files) {
    Lock lock(s_mutex);
    files.clear();
    DIR* d = mount() ? opendir(folder.c_str()) : nullptr;
    if (!d) return false;
    closedir(d);
    walk(folder, "", depth, files);
    return true;
}

bool sd::space(int* totalMb, int* freeMb) {
    Lock lock(s_mutex);
    uint64_t total, free;
    if (!s_card || esp_vfs_fat_info(kRoot, &total, &free) != ESP_OK) return false;
    *totalMb = static_cast<int>(total >> 20);
    *freeMb = static_cast<int>(free >> 20);
    return true;
}

bool sd::append(const std::string& path, const std::string& text) { return appendData(path, text.data(), text.size()); }

bool sd::appendData(const std::string& path, const void* data, size_t size) {
    Lock lock(s_mutex);
    if (!mount()) return false;
    FILE* f = fopen(path.c_str(), "a");
    if (f && writeAll(f, data, size)) return true;
    ESP_LOGW(TAG, "write failed, will look for the card again");
    unmount();
    return false;
}

esp_err_t sd::selfTest(uint32_t seed) {
    Lock lock(s_mutex);
    if (!mount()) return ESP_ERR_NOT_FOUND;
    constexpr const char* kPath = "/sd/inkpad/selftest.tmp";
    constexpr size_t kBlock = 8192;
    constexpr int kBlocks = 32;
    auto* buf = static_cast<uint32_t*>(heap_caps_malloc(kBlock, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    if (!buf) return ESP_ERR_NO_MEM;
    const auto next = [](uint32_t& x) {  // xorshift: repeatable noise
        x ^= x << 13;
        x ^= x >> 17;
        return x ^= x << 5;
    };
    esp_err_t err = ESP_OK;
    uint32_t x = seed | 1;
    FILE* f = fopen(kPath, "wb");
    if (!f) err = ESP_FAIL;
    for (int b = 0; f && err == ESP_OK && b < kBlocks; b++) {
        for (size_t i = 0; i < kBlock / 4; i++) buf[i] = next(x);
        if (fwrite(buf, 1, kBlock, f) != kBlock) err = ESP_FAIL;
    }
    if (f && !writeAll(f, "", 0)) err = ESP_FAIL;
    x = seed | 1;
    f = err == ESP_OK ? fopen(kPath, "rb") : nullptr;
    if (err == ESP_OK && !f) err = ESP_FAIL;
    for (int b = 0; f && err == ESP_OK && b < kBlocks; b++) {
        if (fread(buf, 1, kBlock, f) != kBlock) err = ESP_FAIL;
        for (size_t i = 0; err == ESP_OK && i < kBlock / 4; i++)
            if (buf[i] != next(x)) err = ESP_ERR_INVALID_CRC;
    }
    if (f) fclose(f);
    unlink(kPath);
    free(buf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "self test: %s", esp_err_to_name(err));
        unmount();
    }
    return err;
}
