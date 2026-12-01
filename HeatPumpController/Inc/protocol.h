#ifndef PROTOCOL_H
#define PROTOCOL_H
#include "stm32f4xx_hal.h"
#define PROTO_MAX_PAYLOAD 256u
#define PROTO_MEASUREMENTS 0x10u
#define PROTO_STATUS 0x11u
#define PROTO_GET_MEASUREMENTS 0x20u
#define PROTO_GET_STATUS 0x21u
#define PROTO_SET_CONFIG 0x40u
#define PROTO_CALIBRATE_SENSOR 0x30u
#define PROTO_CALIBRATION_RESULT 0x31u
#define PROTO_GET_CALIBRATION 0x32u
#define PROTO_SET_CALIBRATION 0x33u
#define PROTO_RESET_CALIBRATION 0x34u
#define PROTO_DEBUG_LOG 0x50u
#define PROTO_ACK 0x02u
#define PROTO_ERROR 0x03u
typedef struct __attribute__((packed)) { uint32_t timestamp_ms; uint16_t valid_mask, error_mask; float temperature[10]; float flow_m3h, voltage_v, current_a, cop, power_kw; uint32_t sample_seq; uint8_t reserved[8]; } ProtocolMeasurements;
void Protocol_Init(UART_HandleTypeDef *huart);
void Protocol_Task(void);
void Protocol_SetMeasurements(const ProtocolMeasurements *m);
uint32_t Protocol_Crc32(const uint8_t *data, uint16_t len);
void Protocol_Debug(uint8_t level, uint8_t module, uint16_t code, int32_t a, int32_t b);
#endif
