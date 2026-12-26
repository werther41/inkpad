#pragma once
#include <cstdlib>
constexpr int MALLOC_CAP_SPIRAM = 1, MALLOC_CAP_INTERNAL = 2;
inline void* heap_caps_malloc(size_t n, int) { return malloc(n); }
inline void heap_caps_free(void* p) { free(p); }
inline size_t heap_caps_get_free_size(int) { return 200 * 1024; }
inline size_t heap_caps_get_minimum_free_size(int) { return 100 * 1024; }
inline int heap_caps_monitor_local_minimum_free_size_start() { return 0; }
inline int heap_caps_monitor_local_minimum_free_size_stop() { return 0; }
