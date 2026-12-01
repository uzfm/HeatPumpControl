#pragma once
#include "esp_http_server.h"
void telemetry_init(void);
void telemetry_external_measurement(const uint8_t *payload,uint16_t length);
void telemetry_external_hlw_raw(const uint8_t *payload,uint16_t length);
bool telemetry_pause(unsigned timeout_ms);
void telemetry_resume(void);
uint32_t telemetry_boot_id(void);
bool telemetry_healthy(void);
esp_err_t telemetry_get(httpd_req_t *req);


bool telemetry_recent(httpd_req_t *req,int64_t from,int64_t to,esp_err_t *result);
