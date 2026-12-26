#pragma once
#include <cstdlib>
[[noreturn]] inline void esp_restart() { abort(); }
