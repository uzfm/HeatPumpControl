#include "oled_sh1107.h"
#include <string.h>

extern SPI_HandleTypeDef hspi1;
static uint8_t fb[128 * 16];

static void pin(GPIO_TypeDef *port, uint16_t p, GPIO_PinState s) { HAL_GPIO_WritePin(port, p, s); }
static void cmd(uint8_t v) { pin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET); pin(GPIOA, GPIO_PIN_6, GPIO_PIN_RESET); HAL_SPI_Transmit(&hspi1, &v, 1, HAL_MAX_DELAY); pin(GPIOA, GPIO_PIN_6, GPIO_PIN_SET); }
static void data(const uint8_t *p, uint16_t n) { pin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET); pin(GPIOA, GPIO_PIN_6, GPIO_PIN_RESET); HAL_SPI_Transmit(&hspi1, (uint8_t *)p, n, HAL_MAX_DELAY); pin(GPIOA, GPIO_PIN_6, GPIO_PIN_SET); }

void OLED_Init(void) {
    pin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET); /* DC: command mode */
    pin(GPIOA, GPIO_PIN_6, GPIO_PIN_SET);   /* CS: inactive */
    pin(GPIOB, GPIO_PIN_0, GPIO_PIN_RESET); HAL_Delay(20); pin(GPIOB, GPIO_PIN_0, GPIO_PIN_SET); HAL_Delay(20);
    cmd(0xAE); cmd(0xD5); cmd(0x51); cmd(0xA8); cmd(0x7F); cmd(0xD3); cmd(0x00);
    cmd(0x40); cmd(0xAD); cmd(0x8B); cmd(0xA1); cmd(0xC8); cmd(0xDA); cmd(0x12);
    cmd(0x81); cmd(0x80); cmd(0xD9); cmd(0x22); cmd(0xDB); cmd(0x35); cmd(0xA4); cmd(0xA6); cmd(0xAF);
}

void OLED_TestPattern(void) {
    OLED_Clear();
    for (uint8_t page = 0; page < 16; page++) for (uint8_t x = 0; x < 128; x++)
        if (page == 0 || page == 15 || x == 0 || x == 127 || ((x + page) % 16 == 0)) fb[page * 128 + x] = 0xFF;
}

void OLED_Clear(void) { memset(fb, 0, sizeof fb); }

void OLED_DrawPixel(uint8_t x, uint8_t y, uint8_t on) {
    if (x >= 128 || y >= 128) return;
    uint16_t i = (uint16_t)(y / 8) * 128u + x;
    if (on) fb[i] |= (uint8_t)(1u << (y & 7u));
    else fb[i] &= (uint8_t)~(1u << (y & 7u));
}

void OLED_DrawRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h) {
    for (uint8_t i = 0; i < w; i++) { OLED_DrawPixel(x + i, y, 1); OLED_DrawPixel(x + i, y + h - 1, 1); }
    for (uint8_t i = 0; i < h; i++) { OLED_DrawPixel(x, y + i, 1); OLED_DrawPixel(x + w - 1, y + i, 1); }
}

void OLED_DrawBar(uint8_t x, uint8_t y, uint8_t w, uint8_t h, uint8_t value) {
    OLED_DrawRect(x, y, w, h);
    uint8_t fill = (uint8_t)(((uint16_t)(w - 2) * value) / 100u);
    for (uint8_t yy = 0; yy < h - 2; yy++) for (uint8_t xx = 0; xx < fill; xx++) OLED_DrawPixel(x + 1 + xx, y + 1 + yy, 1);
}

static const uint8_t digit_font[10][5] = {
 {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},
 {0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},
 {0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},{0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E}
};

void OLED_DrawNumber(uint8_t x, uint8_t y, uint16_t value, uint8_t digits) {
    for (int8_t p = (int8_t)digits - 1; p >= 0; p--) {
        uint16_t div = 1; for (int8_t j = 0; j < p; j++) div *= 10;
        uint8_t d = (uint8_t)((value / div) % 10);
        for (uint8_t col = 0; col < 5; col++) for (uint8_t row = 0; row < 7; row++)
            if (digit_font[d][col] & (1u << row)) OLED_DrawPixel((uint8_t)(x + col), (uint8_t)(y + row), 1);
        x += 7;
    }
}

void OLED_DrawNumberBig(uint8_t x, uint8_t y, uint16_t value, uint8_t digits) {
    for (int8_t p=(int8_t)digits-1; p>=0; p--) {
        uint16_t div=1; for (int8_t j=0;j<p;j++) div*=10;
        uint8_t d=(uint8_t)((value/div)%10);
        for (uint8_t col=0;col<5;col++) for (uint8_t row=0;row<7;row++) if (digit_font[d][col]&(1u<<row))
            for (uint8_t sx=0;sx<2;sx++) for (uint8_t sy=0;sy<2;sy++) OLED_DrawPixel((uint8_t)(x+col*2+sx),(uint8_t)(y+row*2+sy),1);
        x+=12;
    }
}

void OLED_DrawFixed1(uint8_t x, uint8_t y, uint16_t value10) {
    OLED_DrawNumber(x, y, (uint16_t)(value10 / 10u), 2);
    x = (uint8_t)(x + 12u);
    OLED_DrawPixel(x, (uint8_t)(y + 6u), 1);
    OLED_DrawNumber((uint8_t)(x + 3u), y, (uint16_t)(value10 % 10u), 1);
}

static const uint8_t font5x7[36][5] = {
 {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},
 {0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},{0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},
 {0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},
 {0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},
 {0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
 {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},
 {0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x7F,0x20,0x18,0x20,0x7F},{0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43}
};

void OLED_DrawText(uint8_t x, uint8_t y, const char *text) {
    while (*text) {
        char c = *text++;
        if (c == ' ') { x += 4; continue; }
        if (c == '.') { OLED_DrawPixel(x, y + 6, 1); x += 4; continue; }
        if (c == ':') { OLED_DrawPixel(x, y + 1, 1); OLED_DrawPixel(x, y + 5, 1); x += 4; continue; }
        uint8_t index = 0;
        if (c >= '0' && c <= '9') index = (uint8_t)(c - '0');
        else if (c >= 'A' && c <= 'Z') index = (uint8_t)(10 + c - 'A');
        else { x += 4; continue; }
        for (uint8_t col = 0; col < 5; col++) for (uint8_t row = 0; row < 7; row++)
            if (font5x7[index][col] & (1u << row)) OLED_DrawPixel((uint8_t)(x + col), (uint8_t)(y + row), 1);
        x += 6;
    }
}

void OLED_DrawTextBig(uint8_t x, uint8_t y, const char *text) {
    while (*text) { char c=*text++; if(c==' '){x+=8;continue;} uint8_t index=0;
        if(c>='0'&&c<='9') index=(uint8_t)(c-'0'); else if(c>='A'&&c<='Z') index=(uint8_t)(10+c-'A'); else {x+=8;continue;}
        for(uint8_t col=0;col<5;col++) for(uint8_t row=0;row<7;row++) if(font5x7[index][col]&(1u<<row))
            for(uint8_t sx=0;sx<2;sx++) for(uint8_t sy=0;sy<2;sy++) OLED_DrawPixel((uint8_t)(x+col*2+sx),(uint8_t)(y+row*2+sy),1);
        x+=12;
    }
}

void OLED_DrawFontString(uint8_t x, uint8_t y, const char *text, FontDef font) {
    while (*text) {
        uint8_t ch = (uint8_t)*text++;
        if (ch < 32u || ch > 126u) { x = (uint8_t)(x + font.FontWidth); continue; }
        uint16_t idx = (uint16_t)(ch - 32u);
        for (uint8_t row=0; row<font.FontHeight; row++) {
            uint16_t bits = font.data[idx * font.FontHeight + row];
            for (uint8_t col=0; col<font.FontWidth; col++)
                OLED_DrawPixel((uint8_t)(x+col),(uint8_t)(y+row),(uint8_t)((bits & (uint16_t)(0x8000u >> col)) != 0u));
        }
        x = (uint8_t)(x + font.FontWidth);
    }
}

void OLED_DrawFontStringCompact(uint8_t x, uint8_t y, const char *text, FontDef font) {
    while (*text) {
        uint8_t ch=(uint8_t)*text++;
        if (ch=='.') { OLED_DrawPixel((uint8_t)(x+1u),(uint8_t)(y+font.FontHeight-2u),1); OLED_DrawPixel((uint8_t)(x+2u),(uint8_t)(y+font.FontHeight-2u),1); x=(uint8_t)(x+4u); continue; }
        if (ch<32u || ch>126u) { x=(uint8_t)(x+font.FontWidth); continue; }
        uint16_t idx=(uint16_t)(ch-32u);
        for(uint8_t row=0;row<font.FontHeight;row++){uint16_t bits=font.data[idx*font.FontHeight+row];for(uint8_t col=0;col<font.FontWidth;col++)OLED_DrawPixel((uint8_t)(x+col),(uint8_t)(y+row),(uint8_t)((bits&(uint16_t)(0x8000u>>col))!=0u));}
        x=(uint8_t)(x+font.FontWidth);
    }
}

void OLED_DrawTextSemi(uint8_t x, uint8_t y, const char *text) {
    OLED_DrawText(x,y,text); OLED_DrawText((uint8_t)(x+1u),y,text);
}

void OLED_DrawTextBold(uint8_t x, uint8_t y, const char *text) {
    OLED_DrawText(x,y,text); OLED_DrawText((uint8_t)(x+1u),y,text);
    OLED_DrawText(x,(uint8_t)(y+1u),text); OLED_DrawText((uint8_t)(x+1u),(uint8_t)(y+1u),text);
}

void OLED_DrawRoundRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h) {
    for (uint8_t i = 2; i < w - 2; i++) { OLED_DrawPixel(x+i,y,1); OLED_DrawPixel(x+i,y+h-1,1); }
    for (uint8_t i = 2; i < h - 2; i++) { OLED_DrawPixel(x,y+i,1); OLED_DrawPixel(x+w-1,y+i,1); }
    OLED_DrawPixel(x+1,y+1,1); OLED_DrawPixel(x+w-2,y+1,1);
    OLED_DrawPixel(x+1,y+h-2,1); OLED_DrawPixel(x+w-2,y+h-2,1);
}

void OLED_DrawCircle(uint8_t cx, uint8_t cy, uint8_t r) {
    int16_t x = -r, y = 0, err = 2 - 2*r;
    do { OLED_DrawPixel((uint8_t)(cx-x),(uint8_t)(cy+y),1); OLED_DrawPixel((uint8_t)(cx-y),(uint8_t)(cy-x),1);
         OLED_DrawPixel((uint8_t)(cx+x),(uint8_t)(cy-y),1); OLED_DrawPixel((uint8_t)(cx+y),(uint8_t)(cy+x),1);
         r = err; if (r <= y) err += ++y*2+1; if (r > x || err > y) err += ++x*2+1;
    } while (x < 0);
}

void OLED_InvertCircle(uint8_t cx, uint8_t cy, uint8_t r) {
    for (int16_t yy=-r; yy<=r; yy++) for (int16_t xx=-r; xx<=r; xx++)
        if (xx*xx + yy*yy <= r*r) { uint8_t x=(uint8_t)(cx+xx), y=(uint8_t)(cy+yy); uint16_t i=(uint16_t)(y/8)*128u+x; fb[i]^=(uint8_t)(1u<<(y&7u)); }
}

void OLED_DrawRing(uint8_t cx, uint8_t cy, uint8_t r, uint8_t value) {
    OLED_DrawCircle(cx,cy,r); OLED_DrawCircle(cx,cy,(uint8_t)(r-2));
    uint8_t dots = (uint8_t)((value * 12u) / 100u);
    for (uint8_t i=0;i<dots;i++) { static const int8_t dx[12]={0,6,11,15,17,15,11,6,0,-6,-11,-15}; static const int8_t dy[12]={-17,-16,-11,-6,0,6,11,16,17,16,11,6}; OLED_DrawPixel((uint8_t)(cx+dx[i]),(uint8_t)(cy+dy[i]),1); }
}

void OLED_DrawBitmap(const uint8_t *bitmap) { memcpy(fb, bitmap, 2048); }

void OLED_Update(void) {
    for (uint8_t page = 0; page < 16; page++) { cmd(0xB0 | page); cmd(0x00); cmd(0x10); data(&fb[page * 128], 128); }
}
