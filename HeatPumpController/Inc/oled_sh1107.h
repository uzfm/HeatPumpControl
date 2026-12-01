#ifndef OLED_SH1107_H
#define OLED_SH1107_H
#include "main.h"
#include "fonts.h"
void OLED_Init(void);
void OLED_TestPattern(void);
void OLED_Update(void);
void OLED_Clear(void);
void OLED_DrawPixel(uint8_t x, uint8_t y, uint8_t on);
void OLED_DrawRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h);
void OLED_DrawBar(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint8_t value);
void OLED_DrawNumber(uint8_t x, uint8_t y, uint16_t value, uint8_t digits);
void OLED_DrawNumberBig(uint8_t x, uint8_t y, uint16_t value, uint8_t digits);
void OLED_DrawFixed1(uint8_t x, uint8_t y, uint16_t value10);
void OLED_DrawText(uint8_t x, uint8_t y, const char *text);
void OLED_DrawTextBig(uint8_t x, uint8_t y, const char *text);
void OLED_DrawFontString(uint8_t x, uint8_t y, const char *text, FontDef font);
void OLED_DrawFontStringCompact(uint8_t x, uint8_t y, const char *text, FontDef font);
void OLED_DrawTextSemi(uint8_t x, uint8_t y, const char *text);
void OLED_DrawTextBold(uint8_t x, uint8_t y, const char *text);
void OLED_DrawRoundRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h);
void OLED_DrawCircle(uint8_t cx, uint8_t cy, uint8_t r);
void OLED_InvertCircle(uint8_t cx, uint8_t cy, uint8_t r);
void OLED_DrawRing(uint8_t cx, uint8_t cy, uint8_t r, uint8_t value);
void OLED_DrawBitmap(const uint8_t *bitmap);
#endif
