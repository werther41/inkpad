#include <cstdlib>
#include <ctime>
#include "core/form.h"
#include "esp_check.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "services.h"

namespace {
constexpr const char* TAG = "settings";
class Nvs {
public:
    Nvs() { ok_ = nvs_open("inkpad", NVS_READWRITE, &h_) == ESP_OK; }
    ~Nvs() {
        if (ok_) nvs_close(h_);
    }
    std::string str(const char* key) {
        size_t n = 0;
        if (!ok_ || nvs_get_str(h_, key, nullptr, &n) != ESP_OK || !n) return "";
        std::string s(n, '\0');
        if (nvs_get_str(h_, key, s.data(), &n) != ESP_OK) return "";
        s.resize(n - 1);
        return s;
    }
    int32_t num(const char* key, int32_t fallback) {
        if (ok_) nvs_get_i32(h_, key, &fallback);
        return fallback;
    }
    bool ok_ = false;
    nvs_handle_t h_ = 0;
};
bool check(esp_err_t err) {
    if (err != ESP_OK) ESP_LOGE(TAG, "save failed: %s", esp_err_to_name(err));
    return err == ESP_OK;
}
}  // namespace

void settings::init() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "settings unreadable, starting fresh");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

std::string settings::wifiName() { return Nvs().str("wifi_name"); }
std::string settings::wifiPassword() { return Nvs().str("wifi_pass"); }

bool settings::saveWifi(const std::string& name, const std::string& password) {
    Nvs n;
    return n.ok_ && check(nvs_set_str(n.h_, "wifi_name", name.c_str())) &&
           check(nvs_set_str(n.h_, "wifi_pass", password.c_str())) && check(nvs_commit(n.h_));
}

int settings::timeZone() {
    const int i = Nvs().num("tz", 0);
    return i >= 0 && i < kTimeZoneCount ? i : 0;
}

void settings::saveTimeZone(int index) {
    if (index < 0 || index >= kTimeZoneCount) return;
    {
        Nvs n;
        if (n.ok_) check(nvs_set_i32(n.h_, "tz", index)) && check(nvs_commit(n.h_));
    }
    applyTimeZone();
}

void settings::applyTimeZone() {
    setenv("TZ", kTimeZones[timeZone()].posix, 1);
    tzset();
}

SoakRecord settings::loadSoak() {
    Nvs n;
    SoakRecord r;
    size_t len = sizeof r;
    if (!n.ok_ || nvs_get_blob(n.h_, "soak", &r, &len) != ESP_OK || len != sizeof r || r.magic != kSoakMagic) return {};
    return r;
}

bool settings::saveSoak(const SoakRecord& r) {
    Nvs n;
    return n.ok_ && check(nvs_set_blob(n.h_, "soak", &r, sizeof r)) && check(nvs_commit(n.h_));
}

std::string settings::museToken() { return Nvs().str("muse_gadget"); }

bool settings::saveMuseToken(const std::string& token) {
    Nvs n;
    return n.ok_ && check(nvs_set_str(n.h_, "muse_gadget", token.c_str())) && check(nvs_commit(n.h_));
}

bool settings::loadMuse(muse::Tokens& out) {
    Nvs n;
    size_t len = 0;
    if (!n.ok_ || nvs_get_blob(n.h_, "muse_login", nullptr, &len) != ESP_OK || !len) return false;
    std::string s(len, '\0');
    return nvs_get_blob(n.h_, "muse_login", s.data(), &len) == ESP_OK && muse::unpackTokens(s, out);
}

bool settings::saveMuse(const muse::Tokens& t) {  // one blob: flash keeps either the old or the new one
    const std::string s = muse::packTokens(t);
    {
        Nvs n;
        if (!n.ok_ || !check(nvs_set_blob(n.h_, "muse_login", s.data(), s.size())) || !check(nvs_commit(n.h_))) return false;
    }
    muse::Tokens back;
    return loadMuse(back) && back.node == t.node && back.access == t.access && back.refresh == t.refresh;
}

bool settings::forgetMuse() {
    Nvs n;
    if (!n.ok_) return false;
    const esp_err_t err = nvs_erase_key(n.h_, "muse_login");
    return err == ESP_ERR_NVS_NOT_FOUND || (check(err) && check(nvs_commit(n.h_)));
}

NotesSettings settings::notes() {
    Nvs n;
    return {n.str("notes_url"), n.str("notes_vault"), n.str("notes_token"), n.str("notes_folders"), n.str("notes_todo")};
}

bool settings::saveNotes(const NotesSettings& s) {
    Nvs n;
    return n.ok_ && check(nvs_set_str(n.h_, "notes_url", s.url.c_str())) && check(nvs_set_str(n.h_, "notes_vault", s.vault.c_str())) &&
           check(nvs_set_str(n.h_, "notes_token", s.token.c_str())) && check(nvs_set_str(n.h_, "notes_folders", s.folders.c_str())) &&
           check(nvs_set_str(n.h_, "notes_todo", s.todoPath.c_str())) && check(nvs_commit(n.h_));
}

int settings::textSize() {
    const int i = Nvs().num("text_size", 1);
    return i >= 0 && i < kTextSizes ? i : 1;
}

void settings::saveTextSize(int size) {
    Nvs n;
    if (n.ok_) check(nvs_set_i32(n.h_, "text_size", size)) && check(nvs_commit(n.h_));
}

std::string settings::geminiKey() { return Nvs().str("gemini_key"); }
std::string settings::geminiModel() {
    const std::string s = Nvs().str("gemini_model");
    return s.empty() ? "gemini-3.5-flash-lite" : s;
}

bool settings::saveGemini(const std::string& key, const std::string& model) {
    Nvs n;
    return n.ok_ && check(nvs_set_str(n.h_, "gemini_key", key.c_str())) && check(nvs_set_str(n.h_, "gemini_model", model.c_str())) && check(nvs_commit(n.h_));
}

bool settings::beeps() { return Nvs().num("beeps", 1); }
void settings::saveBeeps(bool on) {
    Nvs n;
    if (n.ok_) check(nvs_set_i32(n.h_, "beeps", on)) && check(nvs_commit(n.h_));
}

bool settings::wifiOn() { return Nvs().num("wifi_on", 1); }
void settings::saveWifiOn(bool on) {
    Nvs n;
    if (n.ok_) check(nvs_set_i32(n.h_, "wifi_on", on)) && check(nvs_commit(n.h_));
}

int settings::crashCount() { return Nvs().num("crashes", 0); }

void settings::addCrash() {
    const int count = crashCount() + 1;
    Nvs n;
    if (n.ok_) check(nvs_set_i32(n.h_, "crashes", count)) && check(nvs_commit(n.h_));
}
