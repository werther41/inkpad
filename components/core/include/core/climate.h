#pragma once
#include <cstdint>

// The air around inkpad.
struct Climate {
    bool ok = false;
    float celsius = 0, humidity = 0;  // humidity in percent
};

// Reads the 6 bytes of an SHTC3 answer: temperature, checksum, humidity, checksum. Not ok if a checksum is wrong.
Climate readShtc3(const uint8_t raw[6]);
