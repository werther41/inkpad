#pragma once
#include <cstdio>
#define SHIM_LOG(l, tag, f, ...) fprintf(stderr, l " %s: " f "\n", tag __VA_OPT__(,) __VA_ARGS__)
#define ESP_LOGI(tag, f, ...) SHIM_LOG("I", tag, f __VA_OPT__(,) __VA_ARGS__)
#define ESP_LOGW(tag, f, ...) SHIM_LOG("W", tag, f __VA_OPT__(,) __VA_ARGS__)
#define ESP_LOGE(tag, f, ...) SHIM_LOG("E", tag, f __VA_OPT__(,) __VA_ARGS__)
