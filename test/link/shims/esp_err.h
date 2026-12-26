#pragma once
// Stand-ins for the few ESP-IDF functions muse_link.cpp uses, so it can run on the Mac.
using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0, ESP_FAIL = -1;
