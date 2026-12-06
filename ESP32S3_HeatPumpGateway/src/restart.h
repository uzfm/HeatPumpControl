#pragma once
#include <stdbool.h>
#include "esp_err.h"
#include "esp_partition.h"
esp_err_t app_schedule_restart(const esp_partition_t *ota_target, bool rollback);
bool app_restart_pending(void);
