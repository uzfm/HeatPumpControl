# U8g2 мінімізація для STM32 SSD1306 I2C

## Що залишити
- Тільки файли, потрібні для SSD1306 128x64 I2C (u8g2, u8x8, ssd1306, шрифт, мінімальні функції)
- Все інше (mui, інші дисплеї, приклади, зайві .cpp/.h) — видалити

## Дії
1. У LIB/U8g2/src/clib залишити:
   - u8g2_stm32_minimal.h
   - u8g2.h (якщо потрібен для типів)
   - u8g2_setup.c
   - u8g2_buffer.c
   - u8g2_cleardisplay.c
   - u8g2_fonts.c (або тільки потрібний шрифт)
   - u8x8.h
   - u8x8_byte.c
   - u8x8_display.c
   - u8x8_gpio.c
   - u8x8_message.c
   - u8x8_setup.c
   - u8x8_string.c
   - u8x8_d_ssd1306_128x64_noname.c

2. Видалити всі інші .c/.h/.cpp/.h файли з LIB/U8g2/src/clib
3. Видалити LIB/U8g2/examples повністю
4. Видалити LIB/U8g2/src/U8g2lib.cpp, U8g2lib.h, U8x8lib.cpp, U8x8lib.h, MUIU8g2.h
5. Видалити .piopm, CMakeLists.txt, keywords.txt, library.properties, LICENSE, README.md якщо не потрібні

## Після цього
- В CMakeLists.txt залишити тільки потрібні файли
- Перевірити, що проект збирається

---

**Цей файл — інструкція для мінімізації.**