#include <algorithm>
#include <atomic>
#include <cstring>
#include <ctime>
#include <mutex>
#include "board/board.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "services.h"

namespace {
constexpr const char* TAG = "net";
constexpr int kTries = 5;
std::recursive_mutex s_mutex;  // start and stop come from two tasks
std::atomic<Wifi> s_state{Wifi::Off};
std::atomic<bool> s_wanted{false}, s_allowed{true};
std::atomic<uint32_t> s_address{0};
int s_tries;        // event task only, apart from start()
bool s_running;     // under s_mutex
bool s_sntp;        // event task only

void setState(Wifi w) {
    if (s_state.exchange(w) != w) post(Msg::Changed);
}

void onTimeSet(struct timeval* tv) {
    rtc::set(tv->tv_sec);
    ESP_LOGI(TAG, "clock set from the internet");
    post(Msg::Changed);
}

void onEvent(void*, esp_event_base_t base, int32_t id, void* data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START && s_wanted) esp_wifi_connect();
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_address = 0;
        if (!s_wanted) return;
        ESP_LOGW(TAG, "disconnected, reason %d", static_cast<wifi_event_sta_disconnected_t*>(data)->reason);
        if (++s_tries > kTries) {
            setState(Wifi::Failed);
        } else {
            setState(Wifi::Connecting);
            esp_wifi_connect();
        }
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        s_tries = 0;
        s_address = static_cast<ip_event_got_ip_t*>(data)->ip_info.ip.addr;
        if (!s_sntp) {
            esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            cfg.sync_cb = onTimeSet;
            s_sntp = esp_netif_sntp_init(&cfg) == ESP_OK;
        }
        setState(Wifi::Connected);
    }
}
}  // namespace

void net::init() {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    const wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));  // the only stored copy is in settings
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr));
    s_allowed = settings::wifiOn();
    if (settings::wifiName().empty()) s_state = Wifi::NotSetUp;
}

void net::start() {
    std::lock_guard lock(s_mutex);
    const std::string name = settings::wifiName(), pass = settings::wifiPassword();
    stop();
    if (name.empty() || !s_allowed) return;
    wifi_config_t cfg = {};
    memcpy(cfg.sta.ssid, name.data(), std::min(name.size(), sizeof cfg.sta.ssid));
    memcpy(cfg.sta.password, pass.data(), std::min(pass.size(), sizeof cfg.sta.password));
    cfg.sta.threshold.authmode = pass.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    s_tries = 0;
    s_wanted = true;
    setState(Wifi::Connecting);
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err == ESP_OK) err = esp_wifi_start();
    s_running = err == ESP_OK;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "start: %s", esp_err_to_name(err));
        setState(Wifi::Failed);
    }
}

void net::stop() {
    std::lock_guard lock(s_mutex);
    s_wanted = false;
    if (s_running) {
        esp_wifi_disconnect();
        esp_wifi_stop();
        s_running = false;
    }
    s_address = 0;
    setState(settings::wifiName().empty() ? Wifi::NotSetUp : Wifi::Off);
}

void net::allow(bool on) { s_allowed = on; }
bool net::allowed() { return s_allowed; }

void net::fast(bool on) {
    if (const esp_err_t err = esp_wifi_set_ps(on ? WIFI_PS_NONE : WIFI_PS_MIN_MODEM); err != ESP_OK) ESP_LOGW(TAG, "power saving: %s", esp_err_to_name(err));
}

Wifi net::state() { return s_state; }

bool net::wait(uint32_t ms, const volatile bool* cancel) {
    for (uint32_t t = 0; t < ms; t += 100) {
        if (s_state == Wifi::Connected) return true;
        if (s_state == Wifi::Failed || (cancel && *cancel)) return false;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return s_state == Wifi::Connected;
}

std::string net::address() {
    const esp_ip4_addr_t ip = {s_address};
    char b[16];
    return ip.addr ? esp_ip4addr_ntoa(&ip, b, sizeof b) : "";
}

bool net::resolves(const char* host) {
    addrinfo hints = {}, *found = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    const bool ok = getaddrinfo(host, "443", &hints, &found) == 0 && found;
    if (found) freeaddrinfo(found);
    return ok;
}

std::vector<std::string> net::scan() {
    std::lock_guard lock(s_mutex);
    stop();
    std::vector<std::string> names;
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_start() != ESP_OK) return names;
    s_running = true;
    if (esp_wifi_scan_start(nullptr, true) == ESP_OK) {
        uint16_t n = 20;
        std::vector<wifi_ap_record_t> found(n);
        if (esp_wifi_scan_get_ap_records(&n, found.data()) == ESP_OK)
            for (int i = 0; i < n; i++) {  // strongest first
                std::string s(reinterpret_cast<char*>(found[i].ssid));
                if (!s.empty() && std::find(names.begin(), names.end(), s) == names.end()) names.push_back(s);
            }
    }
    stop();
    return names;
}

bool net::startAccessPoint(const char* name, const std::string& password) {
    std::lock_guard lock(s_mutex);
    stop();
    wifi_config_t cfg = {};
    cfg.ap.ssid_len = strlen(name);
    memcpy(cfg.ap.ssid, name, cfg.ap.ssid_len);
    memcpy(cfg.ap.password, password.data(), std::min(password.size(), sizeof cfg.ap.password));
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.ap.max_connection = 2;
    cfg.ap.channel = 1;
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_AP);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_AP, &cfg);
    if (err == ESP_OK) err = esp_wifi_start();
    s_running = err == ESP_OK;
    if (err != ESP_OK) ESP_LOGE(TAG, "access point: %s", esp_err_to_name(err));
    return s_running;
}
