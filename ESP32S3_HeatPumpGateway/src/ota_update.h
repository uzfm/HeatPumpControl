#pragma once
#include "esp_http_server.h"
void ota_update_init(void);
esp_err_t ota_status(httpd_req_t *req);
esp_err_t ota_upload(httpd_req_t *req);
esp_err_t ota_confirm(httpd_req_t *req);
esp_err_t ota_enter_recovery(httpd_req_t *req);
