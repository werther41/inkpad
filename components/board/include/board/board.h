#pragma once
#include <cstdint>
#include <ctime>
#include <string>
#include <utility>
#include <vector>
#include "core/climate.h"
#include "esp_err.h"

namespace i2c {
esp_err_t init();
esp_err_t read(uint8_t address, uint8_t reg, uint8_t* data, size_t len);
esp_err_t write(uint8_t address, uint8_t reg, const uint8_t* data, size_t len);
esp_err_t receive(uint8_t address, uint8_t* data, size_t len);  // without naming a register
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

// SHTC3 temperature and humidity sensor.
namespace climate {
Climate read();  // takes about 25 ms
}  // namespace climate

// PCF85063 clock chip, kept in UTC.
namespace rtc {
esp_err_t init();
bool get(time_t* out);  // false if unreadable or never set
bool set(time_t t);
}  // namespace rtc

// ES8311 sound chip: microphone and speaker, 16 kHz mono. Use from the audio task, except read().
namespace audio {
esp_err_t open();
size_t read(int16_t* samples, size_t count);  // waits for them; 0 on a fault
esp_err_t write(const int16_t* samples, size_t count);
void speaker(bool on);  // the amplifier. Turning it off first lets everything written be heard.
void close();
}  // namespace audio

// SD card at /sd. Safe to call from several tasks.
namespace sd {
constexpr const char* kRoot = "/sd";
bool mount();  // true if mounted, trying again if needed
void unmount();
void close();    // unmounts and stays that way, before sleep or power off
bool mounted();  // never waits
bool space(int* totalMb, int* freeMb);
bool append(const std::string& path, const std::string& text);
bool read(const std::string& path, std::string& out);
// Replaces the file as a whole: after a power cut there is either the old or the new one.
bool write(const std::string& path, const std::string& data);
bool remove(const std::string& path);  // true if it is gone
bool rename(const std::string& from, const std::string& to);  // takes the place of a file already there
// For audio, in pieces. Nothing stays open in between, so a power cut loses only the last piece.
bool appendData(const std::string& path, const void* data, size_t size);
bool overwrite(const std::string& path, size_t offset, const std::string& data);
size_t readAt(const std::string& path, size_t offset, void* data, size_t size);
int64_t size(const std::string& path);  // -1: not there
bool list(const std::string& folder, std::vector<std::pair<std::string, int64_t>>& files);  // names and sizes
// Files in a folder and the folders in it, with paths below it. Hidden ones are left out.
bool tree(const std::string& folder, int depth, std::vector<std::pair<std::string, int64_t>>& files);
// Writes, reads back and removes a test file.
esp_err_t selfTest(uint32_t seed);
}  // namespace sd
