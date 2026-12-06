#pragma once
#include "esp_err.h"
void stm32_pins_init(void);
#include "esp_http_server.h"
esp_err_t stm32_gpio_boot1_get(httpd_req_t *req);
esp_err_t stm32_gpio_boot0_get(httpd_req_t *req);
esp_err_t stm32_gpio_reset_get(httpd_req_t *req);
esp_err_t stm32_gpio_boot_toggle_get(httpd_req_t *req);
esp_err_t stm32_gpio_reset_toggle_get(httpd_req_t *req);
