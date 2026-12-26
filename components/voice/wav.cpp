#include "voice/wav.h"
#include <algorithm>
#include <cmath>

namespace voice {
std::string wavHeader(uint32_t n) {
    std::string h;
    const auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) h += static_cast<char>(v >> (8 * i)); };
    const auto u16 = [&](uint16_t v) { h += static_cast<char>(v), h += static_cast<char>(v >> 8); };
    h += "RIFF", u32(36 + n), h += "WAVEfmt ", u32(16), u16(1), u16(1);
    u32(kRate), u32(kBytesPerSecond), u16(2), u16(16), h += "data", u32(n);
    return h;
}

void Base64::add(const uint8_t* p, size_t n, std::string& out) {
    static const char* const k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < n; i++) {
        rest_[count_++] = p[i];
        if (count_ < 3) continue;
        const uint32_t v = rest_[0] << 16 | rest_[1] << 8 | rest_[2];
        out += k[v >> 18], out += k[v >> 12 & 63], out += k[v >> 6 & 63], out += k[v & 63];
        count_ = 0;
    }
}

void Base64::finish(std::string& out) {
    const size_t left = count_;
    if (!left) return;
    const uint8_t zero[2] = {};
    add(zero, 3 - left, out);
    for (size_t i = left; i < 3; i++) out[out.size() - 3 + i] = '=';
}

size_t beep(int16_t* out, size_t max, int hz, int ms) {
    const size_t n = std::min(max, static_cast<size_t>(kRate) * ms / 1000);
    const float fade = kRate / 100.0f;  // 10 ms
    for (size_t i = 0; i < n; i++) {
        const float edge = std::min({1.0f, i / fade, (n - 1 - i) / fade});
        out[i] = static_cast<int16_t>(9000 * edge * sinf(2 * 3.14159265f * hz * i / kRate));
    }
    return n;
}
}  // namespace voice
