// Pairing over Bluetooth, using Muse's own portable library for the protocol and encryption.
#include <cstring>
#include <mutex>
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "mg_link_setup.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "secure_random.h"
#include "services.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "esp_app_desc.h"
#include "muse_parts.h"

namespace {
constexpr const char* TAG = "muse_pair";
constexpr int64_t kLimitMs = 5 * 60 * 1000;
constexpr uint16_t kNone = BLE_HS_CONN_HANDLE_NONE;

// Bluetooth runs on its own task. Everything it hears is handed over here, because the library wants one caller.
struct Event {
    enum Kind : uint8_t { Connected, Disconnected, Mtu, Write, Press } kind;
    uint16_t value;
    uint8_t* data;
};
std::mutex s_queueMutex;
QueueHandle_t s_queue;  // under s_queueMutex for other tasks; exists only while pairing
std::atomic<uint16_t> s_conn{kNone};
std::atomic<bool> s_stopping{false};
uint16_t s_txHandle;
std::mutex s_statusMutex;
std::string s_status;  // what a read of the TX characteristic returns
char s_name[24];
uint8_t s_mac[6];
std::string s_gadgetToken;
musechat::Note s_note;
bool s_provisioned, s_storageFailed;

int64_t nowMs() { return esp_timer_get_time() / 1000; }

bool push(Event::Kind kind, uint16_t value = 0, uint8_t* data = nullptr) {
    const Event e = {kind, value, data};
    return s_queue && xQueueSend(s_queue, &e, 0) == pdTRUE;
}

int onRx(uint16_t, uint16_t, ble_gatt_access_ctxt* ctxt, void*) {
    const uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
    if (!len) return 0;
    auto* data = static_cast<uint8_t*>(malloc(len));
    if (!data) return BLE_ATT_ERR_INSUFFICIENT_RES;
    if (ble_hs_mbuf_to_flat(ctxt->om, data, len, nullptr) || !push(Event::Write, len, data)) {
        free(data);
        return BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    return 0;
}

int onTxRead(uint16_t, uint16_t, ble_gatt_access_ctxt* ctxt, void*) {
    if (ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) return BLE_ATT_ERR_UNLIKELY;
    std::lock_guard lock(s_statusMutex);
    return os_mbuf_append(ctxt->om, s_status.data(), s_status.size()) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

const ble_uuid128_t kService = BLE_UUID128_INIT(MGLS_SERVICE_UUID_LE);
const ble_uuid128_t kRx = BLE_UUID128_INIT(MGLS_RX_UUID_LE);
const ble_uuid128_t kTx = BLE_UUID128_INIT(MGLS_TX_UUID_LE);
ble_gatt_chr_def s_chars[3];
ble_gatt_svc_def s_services[2];

void advertise();

int onGap(ble_gap_event* e, void*) {
    switch (e->type) {
        case BLE_GAP_EVENT_CONNECT:
            if (e->connect.status) advertise();
            else {
                s_conn = e->connect.conn_handle;
                push(Event::Connected);
            }
            break;
        case BLE_GAP_EVENT_DISCONNECT:
            s_conn = kNone;
            push(Event::Disconnected);
            advertise();
            break;
        case BLE_GAP_EVENT_MTU: push(Event::Mtu, e->mtu.value); break;
        case BLE_GAP_EVENT_ADV_COMPLETE: advertise(); break;
        default: break;
    }
    return 0;
}

void advertise() {
    if (s_stopping) return;
    uint8_t adv[31];
    muse::Tokens t;
    const size_t n = mgls_adv_build(adv, sizeof adv, settings::loadMuse(t));
    ble_hs_adv_fields rsp = {};
    rsp.name = reinterpret_cast<const uint8_t*>(s_name);
    rsp.name_len = strlen(s_name);
    rsp.name_is_complete = 1;
    ble_gap_adv_params p = {};
    p.conn_mode = BLE_GAP_CONN_MODE_UND;
    p.disc_mode = BLE_GAP_DISC_MODE_GEN;
    int rc = ble_gap_adv_set_data(adv, n);
    if (!rc) rc = ble_gap_adv_rsp_set_fields(&rsp);
    if (!rc) rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, nullptr, BLE_HS_FOREVER, &p, onGap, nullptr);
    if (rc && rc != BLE_HS_EALREADY && rc != BLE_HS_EDISABLED) ESP_LOGE(TAG, "advertising failed: %d", rc);
}

void hostTask(void*) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

bool bluetoothOn() {
    if (const esp_err_t err = nimble_port_init(); err != ESP_OK) {
        ESP_LOGE(TAG, "Bluetooth: %s", esp_err_to_name(err));
        return false;
    }
    ble_hs_cfg.sync_cb = advertise;
    ble_hs_cfg.reset_cb = [](int reason) { ESP_LOGW(TAG, "Bluetooth reset, reason %d", reason); };
    ble_svc_gap_init();
    ble_svc_gatt_init();
    memset(s_chars, 0, sizeof s_chars);
    memset(s_services, 0, sizeof s_services);
    s_chars[0].uuid = &kRx.u;
    s_chars[0].access_cb = onRx;
    s_chars[0].flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP;
    s_chars[1].uuid = &kTx.u;
    s_chars[1].access_cb = onTxRead;
    s_chars[1].flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY;
    s_chars[1].val_handle = &s_txHandle;
    s_services[0].type = BLE_GATT_SVC_TYPE_PRIMARY;
    s_services[0].uuid = &kService.u;
    s_services[0].characteristics = s_chars;
    if (ble_gatts_count_cfg(s_services) || ble_gatts_add_svcs(s_services) || ble_svc_gap_device_name_set(s_name)) {
        nimble_port_deinit();
        return false;
    }
    nimble_port_freertos_init(hostTask);
    return true;
}

// The memory can only be freed once the Bluetooth task has really ended.
void bluetoothOff() {
    s_stopping = true;
    ble_gap_adv_stop();
    if (const uint16_t conn = s_conn; conn != kNone) {
        ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        for (int i = 0; i < 20 && s_conn != kNone; i++) vTaskDelay(pdMS_TO_TICKS(50));
    }
    int rc = -1;
    for (int i = 0; i < 3 && (rc = nimble_port_stop()); i++) vTaskDelay(pdMS_TO_TICKS(200));
    if (rc) {
        diag::log("Bluetooth didn't stop, restarting");
        esp_restart();
    }
    nimble_port_deinit();
}

mgls_config_t config() {
    mgls_config_t c = {};
    c.bd_addr = s_mac;
    c.firmware_version = esp_app_get_description()->version;
    c.mgcommands = 0;  // pairing only: inkpad then talks to Muse over its own Wi-Fi
    c.borrow = [](void*, size_t need) { return malloc(need); };
    c.release = [](void*, void* ws) { free(ws); };
    c.notify = [](void*, const uint8_t* data, size_t len) -> int {
        const uint16_t conn = s_conn;
        if (conn == kNone) return -1;
        os_mbuf* om = ble_hs_mbuf_from_flat(data, len);
        if (!om) return MGLS_AGAIN;
        const int rc = ble_gatts_notify_custom(conn, s_txHandle, om);
        return rc == 0 ? MGLS_OK : rc == BLE_HS_ENOMEM || rc == BLE_HS_EAGAIN || rc == BLE_HS_EBUSY ? MGLS_AGAIN : -1;
    };
    c.disconnect = [](void*) {
        if (const uint16_t conn = s_conn; conn != kNone) ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    };
    c.random = [](void*, uint8_t* out, size_t len) { return secure_random(out, len) ? 0 : -1; };
    c.commit = [](void*, const mgls_credentials_t* cred) {
        char node[16];
        snprintf(node, sizeof node, "gadget-%02x%02x%02x", s_mac[3], s_mac[4], s_mac[5]);
        const muse::Tokens t{node, std::string(cred->access_token, cred->access_len), std::string(cred->refresh_token, cred->refresh_len)};
        return settings::saveMuse(t) ? 0 : -1;
    };
    c.erase = [](void*) { return settings::forgetMuse() ? 0 : -1; };
    c.sdk_token = [](void*, size_t* len) -> const char* {
        *len = s_gadgetToken.size();
        return s_gadgetToken.c_str();
    };
    c.event = [](void*, mgls_event e) {
        switch (e) {
            case MGLS_EV_SESSION_STARTED: s_note(MusePhase::Pairing, "Your phone found inkpad."); break;
            case MGLS_EV_CONFIRM_ARMED: s_note(MusePhase::Confirm, ""); break;
            case MGLS_EV_CONFIRMED: s_note(MusePhase::Pairing, "Finishing. Keep the phone close by."); break;
            case MGLS_EV_PROVISIONED: s_provisioned = true; break;
            case MGLS_EV_STORAGE_FAILED: s_storageFailed = true; break;
            case MGLS_EV_CONFIRM_TIMEOUT:
            case MGLS_EV_SESSION_ENDED:
                if (!s_provisioned) s_note(MusePhase::Pairing, std::string("The phone stopped. Try again there and choose ") + s_name + ".");
                break;
            default: break;
        }
    };
    c.log = [](void*, const char* fmt, long a, long b) {  // never contains a token
        char line[120];
        snprintf(line, sizeof line, fmt, a, b);
        ESP_LOGI(TAG, "%s", line);
    };
    c.set_up = [](void*) {
        muse::Tokens t;
        return settings::loadMuse(t);
    };
    c.may_prompt = [](void*, uint32_t since) { return since >= MGLS_RESETUP_PROMPT_MS; };
    return c;
}

void handle(mgls_t& s, const Event& e) {
    switch (e.kind) {
        case Event::Connected: mgls_connected(&s, static_cast<uint32_t>(nowMs())); break;
        case Event::Disconnected: mgls_disconnected(&s); break;
        case Event::Mtu: mgls_mtu_changed(&s, e.value); break;
        case Event::Write: mgls_rx(&s, e.data, e.value); break;
        case Event::Press: mgls_press_key(&s, MGLS_KEY_OTHER); break;  // the middle button, not the talk button
    }
    free(e.data);
}
}  // namespace

void musechat::pressConfirm() {
    std::lock_guard lock(s_queueMutex);
    push(Event::Press);
}

std::string musechat::runPairing(const std::string& gadgetToken, const std::atomic<bool>& cancel, Note note) {
    s_gadgetToken = gadgetToken;
    s_note = note;
    s_provisioned = s_storageFailed = false;
    s_conn = kNone;
    s_stopping = false;
    s_status.clear();
    esp_read_mac(s_mac, ESP_MAC_BT);
    snprintf(s_name, sizeof s_name, "MuseGadget-%02X%02X%02X", s_mac[3], s_mac[4], s_mac[5]);
    {
        std::lock_guard lock(s_queueMutex);
        s_queue = xQueueCreate(256, sizeof(Event));
    }
    const mgls_config_t cfg = config();
    mgls_t setup = {};
    std::string error;
    if (!s_queue || mgls_init(&setup, &cfg) != MGLS_OK || !bluetoothOn()) {
        error = "Bluetooth couldn't start. Turn inkpad off and on, then try again.";
    } else {
        note(MusePhase::Pairing, std::string("In the Muse app, choose ") + s_name + ".");
        const int64_t end = nowMs() + kLimitMs;
        int64_t finishAt = 0;
        bool dismissed = false;
        while (true) {
            Event e;
            if (xQueueReceive(s_queue, &e, pdMS_TO_TICKS(mgls_idle(&setup) ? 200 : 20)) == pdTRUE) {
                // A press that was still queued when the pairing was cancelled must not confirm it.
                if (e.kind != Event::Press || !cancel) handle(setup, e);
            }
            if (cancel && !finishAt) {
                dismissed = mgls_dismiss(&setup);
                finishAt = nowMs() + (dismissed ? 1000 : 0);
            }
            mgls_poll(&setup, static_cast<uint32_t>(nowMs()));
            char status[40];
            const size_t n = mgls_read_status(&setup, status, sizeof status);
            {
                std::lock_guard lock(s_statusMutex);
                s_status.assign(status, n);
            }
            if (s_storageFailed) error = "inkpad couldn't save the connection. Try again.";
            // Let the phone hear the good news before Bluetooth goes away.
            if ((s_provisioned || s_storageFailed) && !finishAt && mgls_idle(&setup)) finishAt = nowMs() + 2000;
            if (finishAt && (nowMs() >= finishAt || (s_provisioned && s_conn == kNone))) break;
            if (nowMs() >= end && !finishAt && !mgls_session_active(&setup)) {
                error = "No phone connected within 5 minutes.";
                break;
            }
            if (nowMs() >= end + 3 * 60 * 1000) {
                error = "Connecting took too long. Try again.";
                break;
            }
        }
        if (s_provisioned) error.clear();
        mgls_abort(&setup);
        bluetoothOff();
    }
    std::lock_guard lock(s_queueMutex);
    if (s_queue) {
        Event e;
        while (xQueueReceive(s_queue, &e, 0) == pdTRUE) free(e.data);
        vQueueDelete(s_queue);
        s_queue = nullptr;
    }
    s_gadgetToken.clear();
    return error;
}
