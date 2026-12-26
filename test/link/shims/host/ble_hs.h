#pragma once
// A stand-in for the Bluetooth stack: pair_main.cpp plays its task and feeds it from the simulated phone.
#include <cstdint>
#include <cstdlib>
#include <string>
constexpr uint16_t BLE_HS_CONN_HANDLE_NONE = 0xFFFF;
constexpr int BLE_HS_EALREADY = 2, BLE_HS_ENOMEM = 6, BLE_HS_EAGAIN = 1, BLE_HS_EBUSY = 15, BLE_HS_EDISABLED = 30, BLE_HS_FOREVER = 0x7FFFFFFF;
constexpr int BLE_ATT_ERR_INSUFFICIENT_RES = 0x11, BLE_ATT_ERR_UNLIKELY = 0x0E, BLE_ERR_REM_USER_CONN_TERM = 0x13;
constexpr int BLE_GATT_ACCESS_OP_READ_CHR = 0, BLE_GATT_ACCESS_OP_WRITE_CHR = 1, BLE_GATT_SVC_TYPE_PRIMARY = 1;
constexpr int BLE_GATT_CHR_F_READ = 2, BLE_GATT_CHR_F_WRITE_NO_RSP = 4, BLE_GATT_CHR_F_WRITE = 8, BLE_GATT_CHR_F_NOTIFY = 16;
enum { BLE_GAP_EVENT_CONNECT, BLE_GAP_EVENT_DISCONNECT, BLE_GAP_EVENT_MTU, BLE_GAP_EVENT_ADV_COMPLETE };
enum { BLE_GAP_CONN_MODE_UND = 2, BLE_GAP_DISC_MODE_GEN = 2, BLE_OWN_ADDR_PUBLIC = 0 };
struct ble_uuid_t { uint8_t type; };
struct ble_uuid128_t { ble_uuid_t u; uint8_t value[16]; };
#define BLE_UUID128_INIT(...) {{128}, {__VA_ARGS__}}
struct os_mbuf { std::string d; };
#define OS_MBUF_PKTLEN(om) ((om)->d.size())
inline int ble_hs_mbuf_to_flat(os_mbuf* om, void* p, uint16_t n, uint16_t*) { om->d.copy(static_cast<char*>(p), n); return 0; }
inline os_mbuf* ble_hs_mbuf_from_flat(const void* p, size_t n) { return new os_mbuf{{static_cast<const char*>(p), n}}; }
inline int os_mbuf_append(os_mbuf* om, const void* p, size_t n) { om->d.append(static_cast<const char*>(p), n); return 0; }
struct ble_gatt_access_ctxt { int op; os_mbuf* om; };
struct ble_gatt_chr_def { const ble_uuid_t* uuid; int (*access_cb)(uint16_t, uint16_t, ble_gatt_access_ctxt*, void*); int flags; uint16_t* val_handle; };
struct ble_gatt_svc_def { int type; const ble_uuid_t* uuid; const ble_gatt_chr_def* characteristics; };
struct ble_gap_event {
    int type;
    struct { int status; uint16_t conn_handle; } connect;
    struct { uint16_t value; } mtu;
};
struct ble_hs_adv_fields { const uint8_t* name; uint8_t name_len; unsigned name_is_complete : 1; };
struct ble_gap_adv_params { int conn_mode, disc_mode; };
struct ble_hs_cfg_t { void (*sync_cb)(); void (*reset_cb)(int); };
extern ble_hs_cfg_t ble_hs_cfg;
int ble_gatts_notify_custom(uint16_t, uint16_t, os_mbuf*);
int ble_gap_terminate(uint16_t, int);
int ble_gap_adv_set_data(const uint8_t*, int);
int ble_gap_adv_rsp_set_fields(const ble_hs_adv_fields*);
int ble_gap_adv_start(int, const void*, int, const ble_gap_adv_params*, int (*)(ble_gap_event*, void*), void*);
int ble_gap_adv_stop();
int ble_gatts_count_cfg(const ble_gatt_svc_def*);
int ble_gatts_add_svcs(const ble_gatt_svc_def*);
