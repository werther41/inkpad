// SSD1677 800x480 panel. Command values follow the Muse SDK's MIT-licensed epd_ssd1677.c
// (Copyright (c) 2026 JoJang2u, limengdu), checked against Waveshare's example for this board.
#include "board/board.h"
#include <cstring>
#include "board/pins.h"
#include "core/canvas.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr const char* TAG = "epd";
constexpr size_t kChunk = 4000;
constexpr int64_t kBusyTimeoutUs = 10 * 1000 * 1000;
spi_device_handle_t s_spi;
uint8_t* s_chunk;     // internal, DMA-capable
uint8_t* s_previous;  // what the glass shows now
bool s_ready;         // a full update has run since the last reset

esp_err_t send(bool data, const uint8_t* p, size_t len) {
    gpio_set_level(pins::kEpdDc, data);
    while (len) {
        const size_t n = len < kChunk ? len : kChunk;
        memcpy(s_chunk, p, n);
        spi_transaction_t t = {};
        t.length = n * 8;
        t.tx_buffer = s_chunk;
        const esp_err_t err = spi_device_polling_transmit(s_spi, &t);
        if (err != ESP_OK) return err;
        p += n;
        len -= n;
    }
    return ESP_OK;
}

esp_err_t cmd(uint8_t c, std::initializer_list<uint8_t> data = {}) {
    const esp_err_t err = send(false, &c, 1);
    return err != ESP_OK || !data.size() ? err : send(true, data.begin(), data.size());
}

esp_err_t waitIdle() {
    const int64_t end = esp_timer_get_time() + kBusyTimeoutUs;
    vTaskDelay(pdMS_TO_TICKS(10));
    while (gpio_get_level(pins::kEpdBusy)) {
        if (esp_timer_get_time() > end) return ESP_ERR_TIMEOUT;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_OK;
}

#define TRY(x)                               \
    do {                                     \
        const esp_err_t e_ = (x);            \
        if (e_ != ESP_OK) return e_;         \
    } while (0)

// Rows run bottom to top, matching Canvas.
esp_err_t writeFrame(uint8_t plane, const uint8_t* frame) {
    TRY(cmd(0x44, {0x00, 0x00, 799 & 0xFF, 799 >> 8}));
    TRY(cmd(0x45, {479 & 0xFF, 479 >> 8, 0x00, 0x00}));
    TRY(cmd(0x4E, {0x00, 0x00}));
    TRY(cmd(0x4F, {479 & 0xFF, 479 >> 8}));
    TRY(cmd(plane));
    return send(true, frame, kFrameBytes);
}

esp_err_t reset() {
    gpio_set_level(pins::kEpdRst, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(pins::kEpdRst, 1);
    vTaskDelay(pdMS_TO_TICKS(50));
    TRY(waitIdle());
    TRY(cmd(0x12));
    TRY(waitIdle());
    TRY(cmd(0x18, {0x80}));                          // built-in temperature sensor
    TRY(cmd(0x0C, {0xAE, 0xC7, 0xC3, 0xC0, 0x80}));  // booster soft start
    TRY(cmd(0x01, {479 & 0xFF, 479 >> 8, 0x02}));
    return cmd(0x11, {0x01});  // x up, y down
}

esp_err_t showFull(const uint8_t* frame) {
    TRY(reset());
    TRY(cmd(0x3C, {0x01}));
    TRY(writeFrame(0x26, frame));
    TRY(writeFrame(0x24, frame));
    TRY(cmd(0x22, {0xF7}));
    TRY(cmd(0x20));
    return waitIdle();
}

// Moves only the pixels that differ between the two planes.
esp_err_t showQuick(const uint8_t* frame) {
    TRY(cmd(0x3C, {0x80}));
    TRY(writeFrame(0x26, s_previous));
    TRY(writeFrame(0x24, frame));
    TRY(cmd(0x22, {0xFF}));
    TRY(cmd(0x20));
    return waitIdle();
}
}  // namespace

esp_err_t epd::init() {
    gpio_config_t out = {};
    out.pin_bit_mask = 1ULL << pins::kEpdRst | 1ULL << pins::kEpdDc;
    out.mode = GPIO_MODE_OUTPUT;
    TRY(gpio_config(&out));
    gpio_config_t in = {};
    in.pin_bit_mask = 1ULL << pins::kEpdBusy;
    in.mode = GPIO_MODE_INPUT;
    in.pull_up_en = GPIO_PULLUP_ENABLE;  // an unplugged panel reads busy and times out
    TRY(gpio_config(&in));
    gpio_set_level(pins::kEpdRst, 1);

    s_chunk = static_cast<uint8_t*>(heap_caps_malloc(kChunk, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    s_previous = static_cast<uint8_t*>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_SPIRAM));
    if (!s_chunk || !s_previous) return ESP_ERR_NO_MEM;

    spi_bus_config_t bus = {};
    bus.mosi_io_num = pins::kEpdMosi;
    bus.miso_io_num = bus.quadwp_io_num = bus.quadhd_io_num = -1;
    bus.sclk_io_num = pins::kEpdSck;
    bus.max_transfer_sz = kChunk;
    TRY(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t dev = {};
    dev.clock_speed_hz = 20 * 1000 * 1000;
    dev.spics_io_num = pins::kEpdCs;
    dev.queue_size = 1;
    return spi_bus_add_device(SPI3_HOST, &dev, &s_spi);
}

esp_err_t epd::show(const uint8_t* frame, bool full) {
    if (!s_spi) return ESP_ERR_INVALID_STATE;
    full = full || !s_ready;
    const int64_t start = esp_timer_get_time();
    const esp_err_t err = full ? showFull(frame) : showQuick(frame);
    s_ready = err == ESP_OK;
    if (s_ready) memcpy(s_previous, frame, kFrameBytes);
    ESP_LOGI(TAG, "%s update: %s, %d ms", full ? "full" : "quick", esp_err_to_name(err),
             static_cast<int>((esp_timer_get_time() - start) / 1000));
    return err;
}

esp_err_t epd::sleep() {
    if (!s_spi) return ESP_ERR_INVALID_STATE;
    s_ready = false;
    return cmd(0x10, {0x01});  // the reset in the next full update wakes it
}
