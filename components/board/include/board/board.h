#pragma once
#include <cstdint>
#include <ctime>
#include <string>
#include "esp_err.h"

namespace i2c {
esp_err_t init();
esp_err_t read(uint8_t address, uint8_t reg, uint8_t* data, size_t len);
esp_err_t write(uint8_t address, uint8_t reg, const uint8_t* data, size_t len);
}  // namespace i2c

// E-paper panel. Use from one task only.
namespace epd {
esp_err_t init();
// frame is kFrameBytes in Canvas layout. A quick update needs a full one before it since power-on or sleep.
esp_err_t show(const uint8_t* frame, bool full);
esp_err_t sleep();
}  // namespace epd

// AXP2101 power chip.
namespace power {
struct Status {
    bool ok, batteryPresent, usb, charging;
    int percent, millivolts;
};
esp_err_t init();
Status read();
void off();  // may return while USB is plugged in
}  // namespace power

// PCF85063 clock chip, kept in UTC.
namespace rtc {
esp_err_t init();
bool get(time_t* out);  // false if unreadable or never set
bool set(time_t t);
}  // namespace rtc

// SD card at /sd. Safe to call from several tasks.
namespace sd {
constexpr const char* kRoot = "/sd";
bool mount();  // true if mounted, trying again if needed
void unmount();
bool mounted();
bool space(int* totalMb, int* freeMb);
bool append(const std::string& path, const std::string& text);
// Writes, reads back and removes a test file.
esp_err_t selfTest(uint32_t seed);
}  // namespace sd
