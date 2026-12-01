#pragma once
#include "esp_http_server.h"
#include <stdint.h>
void flow_config_init(void);
uint32_t flow_accumulation_s(void);
uint32_t flow_pulses_per_liter(void);
esp_err_t flow_get(httpd_req_t *req);
esp_err_t flow_post(httpd_req_t *req);
