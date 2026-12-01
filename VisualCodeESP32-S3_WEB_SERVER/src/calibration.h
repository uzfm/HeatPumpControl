#pragma once
#include <stdint.h>
#include "esp_http_server.h"
#define CAL_CHANNELS 9
typedef struct { uint32_t magic, revision; float gain[CAL_CHANNELS],offset[CAL_CHANNELS]; } calibration_t;
void calibration_init(void);
void calibration_copy(calibration_t *out);
esp_err_t calibration_get(httpd_req_t *req);
esp_err_t calibration_post(httpd_req_t *req);
