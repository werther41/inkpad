// Runs the device's real pairing code against a simulated phone (pair.py) on stdin and stdout.
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <iostream>
#include <mutex>
#include <thread>
#include <unistd.h>
#include "esp_mac.h"
#include "host/ble_hs.h"
#include "muse_parts.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "secure_random.h"
#include "services.h"

ble_hs_cfg_t ble_hs_cfg;
static std::mutex s_m;
static std::condition_variable s_cv;
static std::deque<std::string> s_in;
static std::thread s_host;
static int (*s_gap)(ble_gap_event*, void*);
static const ble_gatt_chr_def* s_chr;
static std::atomic<bool> s_connected{false};
static std::atomic<int> s_busy{0};
static bool s_stop, s_running;

static void say(const std::string& s) {
    static std::mutex m;
    std::lock_guard l(m);
    puts(s.c_str());
    fflush(stdout);
}
static std::string hex(const std::string& d) {
    std::string s;
    char b[3];
    for (unsigned char c : d) s += (snprintf(b, 3, "%02x", c), b);
    return s;
}
static void put(const std::string& s) {
    std::lock_guard l(s_m);
    s_in.push_back(s);
    s_cv.notify_one();
}

bool secure_random(void* p, size_t n) { return s_running ? (arc4random_buf(p, n), true) : false; }
int ble_gatts_notify_custom(uint16_t, uint16_t, os_mbuf* om) {
    const std::string d = om->d;
    delete om;
    if (s_busy > 0 && s_busy-- > 0) return BLE_HS_ENOMEM;
    if (!s_connected) return 7;
    say("N " + hex(d));
    return 0;
}
int ble_gap_terminate(uint16_t, int) { put("disconnect"); return 0; }
int ble_gap_adv_set_data(const uint8_t* p, int n) { say("ADV " + hex({reinterpret_cast<const char*>(p), static_cast<size_t>(n)})); return 0; }
int ble_gap_adv_rsp_set_fields(const ble_hs_adv_fields* f) { say("NAME " + std::string(reinterpret_cast<const char*>(f->name), f->name_len)); return 0; }
int ble_gap_adv_start(int, const void*, int, const ble_gap_adv_params*, int (*cb)(ble_gap_event*, void*), void*) { s_gap = cb; return 0; }
int ble_gap_adv_stop() { return 0; }
int ble_gatts_count_cfg(const ble_gatt_svc_def*) { return 0; }
int ble_gatts_add_svcs(const ble_gatt_svc_def* s) { s_chr = s->characteristics; return 0; }
esp_err_t nimble_port_init() { return ESP_OK; }
esp_err_t nimble_port_deinit() { return ESP_OK; }
void nimble_port_freertos_init(void (*task)(void*)) { s_running = true; s_host = std::thread(task, nullptr); }
int nimble_port_stop() {
    {
        std::lock_guard l(s_m);
        s_stop = true;
        s_cv.notify_one();
    }
    s_host.join();
    return 0;
}
void nimble_port_run() {
    ble_hs_cfg.sync_cb();
    while (true) {
        std::string l;
        {
            std::unique_lock k(s_m);
            s_cv.wait(k, [] { return s_stop || !s_in.empty(); });
            if (s_stop) return;
            l = s_in.front();
            s_in.pop_front();
        }
        ble_gap_event e = {};
        if (l == "connect") {
            s_connected = true;
            e.type = BLE_GAP_EVENT_CONNECT;
            e.connect.conn_handle = 1;
            s_gap(&e, nullptr);
        } else if (l == "disconnect" && s_connected.exchange(false)) {
            say("D");
            e.type = BLE_GAP_EVENT_DISCONNECT;
            s_gap(&e, nullptr);
        } else if (l.starts_with("mtu ")) {
            e.type = BLE_GAP_EVENT_MTU;
            e.mtu.value = atoi(l.c_str() + 4);
            s_gap(&e, nullptr);
        } else if (l.starts_with("rx ")) {
            os_mbuf om;
            for (size_t i = 3; i + 1 < l.size(); i += 2) om.d += static_cast<char>(std::stoi(l.substr(i, 2), nullptr, 16));
            ble_gatt_access_ctxt c = {BLE_GATT_ACCESS_OP_WRITE_CHR, &om};
            if (s_chr[0].access_cb(1, 1, &c, nullptr)) say("X write refused");
        } else if (l == "read") {
            os_mbuf om;
            ble_gatt_access_ctxt c = {BLE_GATT_ACCESS_OP_READ_CHR, &om};
            s_chr[1].access_cb(1, 1, &c, nullptr);
            say("READ " + om.d);
        }
    }
}

static std::mutex s_storeMutex;
static muse::Tokens s_tokens;
static bool s_paired = getenv("PAIRED");
bool settings::loadMuse(muse::Tokens& t) { std::lock_guard l(s_storeMutex); t = s_tokens; return s_paired; }
bool settings::saveMuse(const muse::Tokens& t) {
    if (getenv("SAVE_FAILS")) return false;
    std::lock_guard l(s_storeMutex);
    s_tokens = t;
    return s_paired = true;
}
bool settings::forgetMuse() { return true; }
void diag::log(const std::string& s) { fprintf(stderr, "%s\n", s.c_str()); }

int main() {
    static std::atomic<bool> cancel{false};
    std::thread([] {
        for (std::string l; std::getline(std::cin, l);) {
            if (l == "press") musechat::pressConfirm();
            else if (l == "cancel") cancel = true;
            else if (l.starts_with("busy ")) s_busy = atoi(l.c_str() + 5);
            else put(l);
        }
    }).detach();
    const int rounds = getenv("ROUNDS") ? atoi(getenv("ROUNDS")) : 1;  // Bluetooth must also start a second time
    for (int i = 0; i < rounds; i++) {
        { std::lock_guard l(s_m); s_stop = false; s_in.clear(); }
        const std::string error = musechat::runPairing("mgst_test", cancel, [](MusePhase p, const std::string& s) { say("E " + std::to_string(static_cast<int>(p)) + " " + s); });
        s_running = false;
        s_connected = false;
        muse::Tokens t;
        settings::loadMuse(t);
        say("DONE " + error + "|" + t.node + "|" + t.access + "|" + t.refresh);
    }
    _exit(0);
}
