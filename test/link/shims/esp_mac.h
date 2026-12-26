#pragma once
#include <cstdint>
#include <cstring>
#include "esp_err.h"
enum { ESP_MAC_BT };
inline const char* esp_err_to_name(esp_err_t) { return "error"; }
inline esp_err_t esp_read_mac(uint8_t* m, int) { memcpy(m, "\x44\xbd\x8d\xf7\x05\x1a", 6); return ESP_OK; }
