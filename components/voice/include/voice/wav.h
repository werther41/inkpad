#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace voice {
constexpr int kRate = 16000, kBytesPerSecond = kRate * 2, kMaxSeconds = 5 * 60, kMaxTalkSeconds = 20;  // to Muse: its own gadgets never send more
constexpr size_t kWavHeader = 44;
std::string wavHeader(uint32_t audioBytes);  // 16 kHz, mono, 16 bits

// Base64 in pieces of any size.
class Base64 {
public:
    static size_t length(size_t bytes) { return (bytes + 2) / 3 * 4; }
    void add(const uint8_t* p, size_t n, std::string& out);
    void finish(std::string& out);

private:
    uint8_t rest_[3];
    size_t count_ = 0;
};

// A short tone that starts and ends softly. Returns the number of samples written.
size_t beep(int16_t* out, size_t max, int hz, int ms);
}  // namespace voice
