// SHTC3 temperature and humidity sensor. It sleeps between readings.
#include "board/board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr uint8_t kAddr = 0x70;
// Commands are two bytes.
esp_err_t command(uint16_t c) {
    const uint8_t low = c & 0xFF;
    return i2c::write(kAddr, c >> 8, &low, 1);
}
constexpr uint16_t kWake = 0x3517, kSleep = 0xB098, kMeasure = 0x7866;  // temperature first, without holding the bus
}  // namespace

Climate climate::read() {
    uint8_t raw[6];
    esp_err_t err = command(kWake);
    vTaskDelay(pdMS_TO_TICKS(2) + 1);
    if (err == ESP_OK) err = command(kMeasure);
    vTaskDelay(pdMS_TO_TICKS(20) + 1);
    if (err == ESP_OK) err = i2c::receive(kAddr, raw, sizeof raw);
    command(kSleep);
    const Climate c = err == ESP_OK ? readShtc3(raw) : Climate{};
    if (c.ok) ESP_LOGI("climate", "%.1f C, %.0f%%", c.celsius, c.humidity);
    else ESP_LOGW("climate", "no reading: %s", err == ESP_OK ? "wrong checksum" : esp_err_to_name(err));
    return c;
}
