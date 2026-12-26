#pragma once
// From the Waveshare ESP32-S3-ePaper-3.97 schematic.
#include "driver/gpio.h"

namespace pins {
constexpr gpio_num_t kBoot = GPIO_NUM_0, kUp = GPIO_NUM_4, kMiddle = GPIO_NUM_5, kDown = GPIO_NUM_6;  // low = pressed
constexpr gpio_num_t kPower = GPIO_NUM_1;  // high = pressed (inverted by T1); can wake from deep sleep
constexpr gpio_num_t kEpdBusy = GPIO_NUM_3, kEpdRst = GPIO_NUM_46, kEpdDc = GPIO_NUM_9, kEpdCs = GPIO_NUM_10,
                     kEpdSck = GPIO_NUM_11, kEpdMosi = GPIO_NUM_12;
constexpr gpio_num_t kSdClk = GPIO_NUM_16, kSdCmd = GPIO_NUM_17, kSdD0 = GPIO_NUM_15, kSdD1 = GPIO_NUM_7,
                     kSdD2 = GPIO_NUM_8, kSdD3 = GPIO_NUM_18;
constexpr gpio_num_t kI2cSda = GPIO_NUM_41, kI2cScl = GPIO_NUM_42;
constexpr gpio_num_t kI2sMclk = GPIO_NUM_13, kI2sBclk = GPIO_NUM_14, kI2sWs = GPIO_NUM_47, kI2sIn = GPIO_NUM_21, kI2sOut = GPIO_NUM_48;
constexpr gpio_num_t kSpeakerAmp = GPIO_NUM_39;  // high = on
}  // namespace pins
