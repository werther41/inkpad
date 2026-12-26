#pragma once
#include <chrono>
#include <cstdint>
#include <cstdlib>
// Runs faster than real time if asked, to reach the long time limits quickly.
inline int64_t esp_timer_get_time() {
    static const auto start = std::chrono::steady_clock::now();
    static const int speed = getenv("SPEED") ? atoi(getenv("SPEED")) : 1;
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count() * speed;
}
