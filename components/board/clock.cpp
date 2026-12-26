#include "board/board.h"

namespace {
constexpr uint8_t kAddr = 0x51;
uint8_t toBcd(int v) { return v / 10 << 4 | v % 10; }
int fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

// Days since 1970 for a proleptic Gregorian date, so the chip can be read as UTC
// whatever the local time zone is set to.
int64_t days(int y, int m, int d) {
    y -= m <= 2;
    const int era = y / 400, yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097LL + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}
}  // namespace

esp_err_t rtc::init() {
    const uint8_t noClockOut = 0x07;  // unused output off, no alarms
    return i2c::write(kAddr, 0x01, &noClockOut, 1);
}

bool rtc::get(time_t* out) {
    uint8_t r[7];
    if (i2c::read(kAddr, 0x04, r, sizeof r) != ESP_OK || r[0] & 0x80) return false;  // top bit: clock had stopped
    const int s = fromBcd(r[0] & 0x7F), mi = fromBcd(r[1] & 0x7F), h = fromBcd(r[2] & 0x3F);
    const int d = fromBcd(r[3] & 0x3F), mo = fromBcd(r[5] & 0x1F), y = 2000 + fromBcd(r[6]);
    if (s > 59 || mi > 59 || h > 23 || d < 1 || d > 31 || mo < 1 || mo > 12 || y < 2026) return false;
    *out = days(y, mo, d) * 86400 + h * 3600 + mi * 60 + s;
    return true;
}

bool rtc::set(time_t t) {
    struct tm g;
    gmtime_r(&t, &g);
    const uint8_t r[7] = {toBcd(g.tm_sec), toBcd(g.tm_min), toBcd(g.tm_hour), toBcd(g.tm_mday),
                          toBcd(g.tm_wday), toBcd(g.tm_mon + 1), toBcd(g.tm_year % 100)};
    return i2c::write(kAddr, 0x04, r, sizeof r) == ESP_OK;
}
