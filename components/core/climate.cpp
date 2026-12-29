#include "core/climate.h"
#include <algorithm>
#include <cmath>

namespace {
// From readings beside another thermometer on 2026-12-29, see docs/climate.md. Cooling is a rough estimate.
constexpr float kWarmest = 4.5f, kWarmingSeconds = 700, kCoolingSeconds = 240;

uint8_t checksum(const uint8_t* p) {
    uint8_t crc = 0xFF;
    for (int i = 0; i < 2; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) crc = static_cast<uint8_t>(crc & 0x80 ? crc << 1 ^ 0x31 : crc << 1);
    }
    return crc;
}
}  // namespace

Climate readShtc3(const uint8_t raw[6]) {
    if (checksum(raw) != raw[2] || checksum(raw + 3) != raw[5]) return {};
    const float t = static_cast<float>(raw[0] << 8 | raw[1]) / 65536, h = static_cast<float>(raw[3] << 8 | raw[4]) / 65536;
    return {true, 175 * t - 45, std::clamp(100 * h, 0.0f, 100.0f)};
}

void Warmth::pass(float seconds, bool awake) {
    const float to = awake ? kWarmest : 0;
    degrees = to + (degrees - to) * std::exp(-std::max(seconds, 0.0f) / (awake ? kWarmingSeconds : kCoolingSeconds));
}
