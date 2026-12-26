#pragma once
#include <cstdint>
#include <stdlib.h>
inline uint32_t esp_random() { return arc4random(); }
inline void esp_fill_random(void* p, size_t n) { arc4random_buf(p, n); }
