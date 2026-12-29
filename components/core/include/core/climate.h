#pragma once
#include <cstdint>

// The air around inkpad.
struct Climate {
    bool ok = false;
    float celsius = 0, humidity = 0;  // humidity in percent
};

// Reads the 6 bytes of an SHTC3 answer: temperature, checksum, humidity, checksum. Not ok if a checksum is wrong.
// This is what the sensor feels. inkpad's own warmth is still in it.
Climate readShtc3(const uint8_t raw[6]);

// How much inkpad warms its own sensor: more the longer it is awake, and less again in standby.
struct Warmth {
    float degrees = 0;
    void pass(float seconds, bool awake);
};
