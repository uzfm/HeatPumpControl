ESP Flash Loader — прошивальник ESP32

1. Підключіть ESP32-S3 USB.
2. Запустіть ESP32_HeatPump_Main_Flasher.exe.
3. Вкажіть COM-порт, наприклад COM6.
4. Натисніть «Прошити ESP32».

Main після збірки шукайте тут:
ESP32S3_HeatPumpGateway\.pio\build\esp32-s3\firmware.bin

Recovery після збірки шукайте тут:
ESP32S3_HeatPumpGateway\recovery\.pio\build\recovery\firmware.bin

Для main використовуйте адресу 0x70000.
Для recovery використовуйте адресу 0x10000.
Recovery, bootloader і таблиця розділів не змінюються, якщо прошивається main.
