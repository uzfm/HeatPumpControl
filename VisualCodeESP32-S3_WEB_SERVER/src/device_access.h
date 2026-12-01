#pragma once
#include "esp_http_server.h"
void device_access_start(void);
esp_err_t device_access_register(httpd_handle_t public_server,const httpd_uri_t *uri);
bool device_access_is_secure(httpd_req_t *req);
