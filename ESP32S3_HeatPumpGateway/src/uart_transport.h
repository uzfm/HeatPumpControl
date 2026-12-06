#pragma once
#include <stdint.h>
#include <stdbool.h>
bool uart_rpc(uint8_t type,const uint8_t *data,uint16_t len,uint8_t expected,uint8_t *out,uint16_t *outlen);
void uart_transport_init(void);
void uart_transport_set_flash_mode(bool active);
