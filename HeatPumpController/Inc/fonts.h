
#ifndef _FONTS_H
#define _FONTS_H

#include <stdint.h>

#include <stdint.h>

//
//  Structure used to define fonts
//
typedef struct {
    const uint8_t FontWidth;    /* Font width in pixels */
    uint8_t FontHeight;         /* Font height in pixels */
    const uint16_t *data;       /* Pointer to data font data array */
} FontDef;

//
//  Export the 3 available fonts
//
extern FontDef Font_6x8;
extern FontDef Font_7x10;
extern FontDef Font_11x18;
extern FontDef Font_16x26;
// Ukrainian fonts
extern FontDef Font_7x10_ukr;
extern FontDef Font_11x18_ukr;
extern FontDef Font_16x26_ukr;

#include <stdint.h>
// --- Додатково: таблиця відповідності для кирилиці ---
uint16_t SH1106_map_unicode_ukr(uint16_t unicode);


#endif  // _FONTS_H
