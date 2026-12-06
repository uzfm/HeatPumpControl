#pragma once
#include <stdint.h>
typedef struct {float values[11];float flow_hz;uint32_t sequence,stm32_ms;uint16_t valid_mask,error_mask;} hp_measurement_t;
void hp_decode_measurement(const uint8_t *payload,uint16_t length,hp_measurement_t *out);
