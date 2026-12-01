#include "stm32_pins.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#define BOOT0 GPIO_NUM_4
#define NRST GPIO_NUM_5
static int boot_latched;
static int reset_latched = 1;
static void init_pins(void){gpio_set_direction(BOOT0,GPIO_MODE_OUTPUT);gpio_set_direction(NRST,GPIO_MODE_OUTPUT);}
void stm32_pins_init(void){init_pins();gpio_set_level(BOOT0,0);gpio_set_level(NRST,1);vTaskDelay(pdMS_TO_TICKS(120));gpio_set_level(NRST,0);vTaskDelay(pdMS_TO_TICKS(120));gpio_set_level(NRST,1);}
static esp_err_t state(httpd_req_t *req){char out[48];snprintf(out,sizeof(out),"boot0=%d nrst=%d",boot_latched,reset_latched);return httpd_resp_sendstr(req,out);}
esp_err_t stm32_gpio_boot1_get(httpd_req_t *req){init_pins();gpio_set_level(BOOT0,1);return state(req);}
esp_err_t stm32_gpio_boot0_get(httpd_req_t *req){init_pins();gpio_set_level(BOOT0,0);return state(req);}
esp_err_t stm32_gpio_reset_get(httpd_req_t *req){init_pins();gpio_set_level(NRST,0);vTaskDelay(pdMS_TO_TICKS(120));gpio_set_level(NRST,1);return state(req);}
esp_err_t stm32_gpio_boot_toggle_get(httpd_req_t *req){init_pins();boot_latched=!boot_latched;gpio_set_level(BOOT0,boot_latched);return state(req);}
esp_err_t stm32_gpio_reset_toggle_get(httpd_req_t *req){init_pins();reset_latched=!reset_latched;gpio_set_level(NRST,reset_latched);return state(req);}
