#pragma once
#include "esp_http_server.h"
esp_err_t dashboard_config_get(httpd_req_t *req);
esp_err_t dashboard_config_post(httpd_req_t *req);
