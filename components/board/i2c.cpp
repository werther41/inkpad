#include "board/board.h"
#include <cstring>
#include "board/pins.h"
#include "driver/i2c_master.h"

namespace {
i2c_master_bus_handle_t s_bus;
struct Device {
    uint8_t address;
    i2c_master_dev_handle_t handle;
};
Device s_devices[] = {{0x34, nullptr}, {0x51, nullptr}, {0x18, nullptr}, {0x70, nullptr}};  // power chip, clock, sound, temperature

i2c_master_dev_handle_t find(uint8_t address) {
    for (auto& d : s_devices)
        if (d.address == address) return d.handle;
    return nullptr;
}
}  // namespace

esp_err_t i2c::init() {
    i2c_master_bus_config_t bus = {};
    bus.i2c_port = I2C_NUM_0;
    bus.sda_io_num = pins::kI2cSda;
    bus.scl_io_num = pins::kI2cScl;
    bus.clk_source = I2C_CLK_SRC_DEFAULT;
    bus.glitch_ignore_cnt = 7;
    bus.flags.enable_internal_pullup = true;
    esp_err_t err = i2c_new_master_bus(&bus, &s_bus);
    for (auto& d : s_devices) {
        if (err != ESP_OK) return err;
        i2c_device_config_t dev = {};
        dev.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        dev.device_address = d.address;
        dev.scl_speed_hz = 400000;
        err = i2c_master_bus_add_device(s_bus, &dev, &d.handle);
    }
    return err;
}

// The IDF driver locks the bus itself, so these are safe from any task.
esp_err_t i2c::read(uint8_t address, uint8_t reg, uint8_t* data, size_t len) {
    auto h = find(address);
    return h ? i2c_master_transmit_receive(h, &reg, 1, data, len, 50) : ESP_ERR_INVALID_STATE;
}

esp_err_t i2c::receive(uint8_t address, uint8_t* data, size_t len) {
    auto h = find(address);
    return h ? i2c_master_receive(h, data, len, 50) : ESP_ERR_INVALID_STATE;
}

esp_err_t i2c::write(uint8_t address, uint8_t reg, const uint8_t* data, size_t len) {
    uint8_t buf[17];
    auto h = find(address);
    if (!h || len >= sizeof buf) return ESP_ERR_INVALID_STATE;
    buf[0] = reg;
    memcpy(buf + 1, data, len);
    return i2c_master_transmit(h, buf, len + 1, 50);
}
