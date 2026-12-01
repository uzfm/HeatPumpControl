#pragma once
#include <stdint.h>
#include "esp_http_server.h"
#define HISTORY_CHANNELS 11
void history_init(void);
void history_accept(int64_t epoch_ms, const float *values);
bool history_flush(void);
esp_err_t history_get(httpd_req_t *req);
