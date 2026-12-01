#pragma once
#include <stdbool.h>
#include "esp_http_server.h"
#include "calibration.h"
void storage_init(void);
void storage_submit(const char *row, int64_t epoch_ms, const float *values, const calibration_t *calibration, bool history_valid);
bool storage_ready(void);
void storage_restore(double *electricity, double *heat, unsigned long *sequence);
bool storage_prepare_restart(unsigned timeout_ms);
esp_err_t storage_status(httpd_req_t *req);

esp_err_t storage_files(httpd_req_t *req);
esp_err_t storage_file(httpd_req_t *req);

void storage_day_restore(int64_t epoch,double *electricity,double *heat);
