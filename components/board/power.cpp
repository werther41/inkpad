#include "board/board.h"
#include "esp_log.h"

namespace {
constexpr const char* TAG = "power";
constexpr uint8_t kAddr = 0x34;

esp_err_t get(uint8_t reg, uint8_t* v) { return i2c::read(kAddr, reg, v, 1); }

// Changes only the bits in mask.
esp_err_t change(uint8_t reg, uint8_t mask, uint8_t value) {
    uint8_t v;
    esp_err_t err = get(reg, &v);
    if (err != ESP_OK) return err;
    v = (v & ~mask) | (value & mask);
    return i2c::write(kAddr, reg, &v, 1);
}
}  // namespace

esp_err_t power::init() {
    uint8_t id;
    esp_err_t err = get(0x03, &id);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "power chip not answering: %s", esp_err_to_name(err));
        return err;
    }
    const struct {
        uint8_t reg, mask, value;
    } setup[] = {
        {0x92, 0x1F, 28}, {0x93, 0x1F, 28}, {0x94, 0x1F, 28},  // ALDO1-3 at 3.3 V: amp control, audio, screen
        {0x90, 0x07, 0x07},                                    // and switched on
        {0x15, 0x0F, 0x06},                                    // USB input: back off below 4.36 V,
        {0x16, 0x07, 0x02},                                    // and take at most 900 mA
        {0x24, 0x07, 0x02},                                    // cut off at 2.8 V to protect the battery
        {0x61, 0x03, 0x02},                                    // charge gently first at 50 mA,
        {0x62, 0x1F, 0x08},                                    // then 200 mA, as in Waveshare's firmware,
        {0x63, 0x1F, 0x11},                                    // stop at 25 mA
        {0x64, 0x07, 0x03},                                    // and 4.2 V
        {0x30, 0x01, 0x01}, {0x68, 0x01, 0x01},                // measure and detect the battery
        {0x27, 0x0F, 0x05},                                    // PWR: 6 s hold cuts power, 512 ms turns on
        {0x22, 0x03, 0x02},                                    // that hold powers off and does not restart
        {0x40, 0xFF, 0x00}, {0x41, 0xFF, 0x00}, {0x42, 0xFF, 0x00},  // no interrupts: we read PWR on GPIO1
    };
    for (const auto& s : setup) {
        const esp_err_t e = change(s.reg, s.mask, s.value);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "register 0x%02x: %s", s.reg, esp_err_to_name(e));
            err = e;
        }
    }
    ESP_LOGI(TAG, "power chip id 0x%02x", id);
    return err;
}

power::Status power::read() {
    Status s = {};
    uint8_t st[2], mv[2], pct;
    if (i2c::read(kAddr, 0x00, st, 2) != ESP_OK || i2c::read(kAddr, 0x34, mv, 2) != ESP_OK || get(0xA4, &pct) != ESP_OK) return s;
    s.ok = true;
    s.usb = st[0] & 0x20;
    s.batteryPresent = st[0] & 0x08;
    s.charging = (st[1] >> 5 & 3) == 1;
    s.percent = s.batteryPresent && pct <= 100 ? pct : -1;
    s.millivolts = s.batteryPresent ? (mv[0] & 0x1F) << 8 | mv[1] : 0;
    return s;
}

void power::off() {
    ESP_LOGW(TAG, "powering off");
    change(0x10, 0x01, 0x01);
}
