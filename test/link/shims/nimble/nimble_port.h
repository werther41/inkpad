#pragma once
#include "esp_err.h"
esp_err_t nimble_port_init();
esp_err_t nimble_port_deinit();
int nimble_port_stop();
void nimble_port_run();
