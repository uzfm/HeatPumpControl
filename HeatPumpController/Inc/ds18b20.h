#ifndef DS18B20_H
#define DS18B20_H
#include "stm32f4xx_hal.h"
void DS18B20_Init(void);
uint8_t DS18B20_Scan(void);
uint8_t DS18B20_GetCount(void);
uint8_t DS18B20_ReadTemperatureAt(uint8_t index, int16_t *temp10);
uint8_t DS18B20_StartConversion(uint8_t index);
uint8_t DS18B20_ReadScratchpadTemperature(uint8_t index, int16_t *temp10);
uint8_t DS18B20_ReadTemperature(int16_t *temp10);
#endif
