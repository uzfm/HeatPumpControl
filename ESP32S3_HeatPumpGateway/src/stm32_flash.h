#pragma once
// STM32 ROM bootloader operations
#include "esp_http_server.h"
esp_err_t stm32_erase_post(httpd_req_t *req);
esp_err_t stm32_flash_post(httpd_req_t *req);
esp_err_t stm32_progress_get(httpd_req_t *req);
esp_err_t stm32_pins_post(httpd_req_t *req);
esp_err_t stm32_boot1_get(httpd_req_t *req);
esp_err_t stm32_boot0_get(httpd_req_t *req);
esp_err_t stm32_reset_get(httpd_req_t *req);
