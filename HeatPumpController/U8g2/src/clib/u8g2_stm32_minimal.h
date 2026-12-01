// Minimal U8g2 header for STM32 SSD1306 I2C 128x64 only
#ifndef U8G2_STM32_MINIMAL_H
#define U8G2_STM32_MINIMAL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct u8g2_struct u8g2_t;
typedef struct u8x8_struct u8x8_t;
typedef uint8_t (*u8x8_msg_cb)(u8x8_t *u8x8, uint8_t msg, uint8_t arg_int, void *arg_ptr);

typedef struct u8g2_cb_struct u8g2_cb_t;

// Rotation callback
extern const u8g2_cb_t u8g2_cb_r0;
#define U8G2_R0 (&u8g2_cb_r0)

// Main setup for SSD1306 I2C 128x64
void u8g2_Setup_ssd1306_i2c_128x64_noname_f(
    u8g2_t *u8g2,
    const u8g2_cb_t *rotation,
    u8x8_msg_cb byte_cb,
    u8x8_msg_cb gpio_and_delay_cb
);

// Core API
void u8g2_InitDisplay(u8g2_t *u8g2);
void u8g2_SetPowerSave(u8g2_t *u8g2, uint8_t is_enable);
void u8g2_ClearBuffer(u8g2_t *u8g2);
void u8g2_SendBuffer(u8g2_t *u8g2);
void u8g2_SetI2CAddress(u8g2_t *u8g2, uint8_t address);

#ifdef __cplusplus
}
#endif

#endif // U8G2_STM32_MINIMAL_H
