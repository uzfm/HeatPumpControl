# HeatPumpControl dual-OTA release

## Файли релізу

- `ESP32S3_HeatPumpGateway_FirstFlash.bin` — перше прошивання ESP32-S3 одним файлом через USB-програму. Адреса `0x0`.
- `ESP32S3_HeatPumpGateway_DualOTA.bin` — BIN для подальшого OTA через сторінку налаштувань.
- `STM32F103C8T6_HeatPump_Release.hex` — прошивка STM32 через ST-LINK або вебсторінку ESP32.
- `STM32F103C8T6_HeatPump_Release.bin` — той самий образ STM32 у BIN.
- `ESP_Flash_Loader.exe` — програма першого прошивання ESP32 через USB; у ній вибирається COM-порт і BIN.

## Адреси

Для першого повного запису `ESP32S3_HeatPumpGateway_FirstFlash.bin` прошивається за адресою `0x0`.
Для ручного запису окремих частин: bootloader `0x0`, partitions `0x8000`, ota-data `0x10000`, main OTA0 `0x20000`.

Після першого запуску:

- панель: `http://192.168.0.9/`;
- налаштування та OTA: `http://192.168.0.9:81/settings`.

Схема використовує два OTA-слоти приблизно по 1,94 МБ. Recovery та старе HTTPS-оновлення до цього релізу не належать.
