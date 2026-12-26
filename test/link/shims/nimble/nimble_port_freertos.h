#pragma once
void nimble_port_freertos_init(void (*task)(void*));
inline void nimble_port_freertos_deinit() {}
