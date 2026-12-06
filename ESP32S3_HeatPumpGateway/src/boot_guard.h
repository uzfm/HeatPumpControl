#pragma once

#include <stdbool.h>
#include "esp_err.h"

/* Стан запуску основної прошивки для recovery-механізму. */
esp_err_t boot_guard_begin(void);
esp_err_t boot_guard_mark_ready(void);
bool boot_guard_previous_was_ready(void);
unsigned boot_guard_attempts(void);
