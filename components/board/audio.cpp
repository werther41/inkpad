// ES8311 codec over I2S. The register sequence follows Espressif's esp_codec_dev (Apache-2.0), reduced to the one
// setting used here: 16 kHz, 16 bits, clock from the ESP32 at 256 times the sample rate.
#include "board/board.h"
#include <iterator>
#include "board/pins.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr const char* TAG = "audio";
constexpr uint8_t kAddress = 0x18;
constexpr int kRate = 16000, kDmaFrames = 512, kDmaCount = 6;
constexpr uint8_t kMicGain30Db = 5, kVolume = 0xBF;  // 0xBF = as recorded, 0.5 dB a step
// Speech at a normal distance reached full scale at 30 dB. 3 dB less in the first amplifier, before anything can clip, and
// 1 dB more at the end: 20% lower in all.
constexpr uint8_t kMicAmp27Db = 0x19, kMicVolume = 0xC1;  // 3 dB a step; 0xBF = unchanged, 0.5 dB a step
i2s_chan_handle_t s_tx, s_rx;

struct Reg {
    uint8_t reg, value;
};
esp_err_t send(const Reg* regs, size_t n) {
    for (size_t i = 0; i < n; i++) {
        esp_err_t err = i2c::write(kAddress, regs[i].reg, &regs[i].value, 1);
        if (err != ESP_OK) err = i2c::write(kAddress, regs[i].reg, &regs[i].value, 1);  // the first one after power-up can fail
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}

constexpr Reg kStart[] = {
    {0x44, 0x08}, {0x44, 0x08},                                            // less sensitive to noise on I2C
    {0x0D, 0xFA}, {0x01, 0x30}, {0x02, 0x00}, {0x03, 0x10}, {0x16, 0x24}, {0x04, 0x10}, {0x05, 0x00}, {0x0B, 0x00}, {0x0C, 0x00},
    {0x10, 0x1F}, {0x11, 0x7F}, {0x00, 0x80}, {0x01, 0x3F}, {0x13, 0x10}, {0x1B, 0x0A}, {0x1C, 0x6A}, {0x44, 0x08},
    {0x02, 0x00}, {0x05, 0x00}, {0x03, 0x10}, {0x04, 0x20}, {0x07, 0x00}, {0x08, 0xFF}, {0x06, 0x03},  // clock dividers
    {0x09, 0x0C}, {0x0A, 0x0C},                                            // I2S, 16 bits
    {0x17, kMicVolume}, {0x0E, 0x02}, {0x12, 0x00}, {0x14, kMicAmp27Db}, {0x0D, 0x01}, {0x15, 0x40}, {0x37, 0x08}, {0x45, 0x00},
    {0x16, kMicGain30Db}, {0x32, kVolume}, {0x31, 0x00},
};
constexpr Reg kStop[] = {{0x32, 0x00}, {0x17, 0x00}, {0x0E, 0xFF}, {0x12, 0x02}, {0x14, 0x00}, {0x0D, 0xFA}, {0x15, 0x00}, {0x02, 0x10},
                         {0x00, 0x00}, {0x00, 0x1F}, {0x01, 0x30}, {0x01, 0x00}, {0x45, 0x00}, {0x0D, 0xFC}, {0x02, 0x00}};

esp_err_t start() {
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.dma_desc_num = kDmaCount;
    chan.dma_frame_num = kDmaFrames;
    chan.auto_clear_after_cb = true;  // silence, not repeats, when nothing is playing
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan, &s_tx, &s_rx), TAG, "channel");
    i2s_std_config_t cfg = {};
    cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kRate);
    cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    cfg.gpio_cfg = {pins::kI2sMclk, pins::kI2sBclk, pins::kI2sWs, pins::kI2sOut, pins::kI2sIn, {}};
    cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &cfg), TAG, "speaker");
    cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &cfg), TAG, "microphone");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "speaker");  // it makes the clocks for both
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "microphone");
    return send(kStart, std::size(kStart));
}
}  // namespace

esp_err_t audio::open() {
    const esp_err_t err = start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "couldn't start: %s", esp_err_to_name(err));
        close();
    }
    return err;
}

size_t audio::read(int16_t* samples, size_t count) {
    size_t got = 0;
    return i2s_channel_read(s_rx, samples, count * 2, &got, 500) == ESP_OK ? got / 2 : 0;
}

esp_err_t audio::write(const int16_t* samples, size_t count) {
    size_t sent;
    return i2s_channel_write(s_tx, samples, count * 2, &sent, 1000);
}

void audio::speaker(bool on) {
    if (!on) vTaskDelay(pdMS_TO_TICKS(kDmaFrames * kDmaCount * 1000 / kRate + 20));
    gpio_set_level(pins::kSpeakerAmp, on);
    if (on) vTaskDelay(pdMS_TO_TICKS(20));
}

void audio::close() {
    gpio_set_level(pins::kSpeakerAmp, 0);
    send(kStop, std::size(kStop));
    for (i2s_chan_handle_t* c : {&s_tx, &s_rx}) {
        if (!*c) continue;
        i2s_channel_disable(*c);  // an error only means it wasn't running
        i2s_del_channel(*c);
        *c = nullptr;
    }
}
