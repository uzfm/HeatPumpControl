#pragma once
#include "esp_http_server.h"
#include <stdint.h>
void stream_config_init(void);
uint32_t stream_transmit_ms(void);
uint32_t stream_record_ms(void);
esp_err_t stream_get(httpd_req_t *req);
esp_err_t stream_post(httpd_req_t *req);
