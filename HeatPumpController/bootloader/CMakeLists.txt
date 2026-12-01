cmake_minimum_required(VERSION 3.20)
project(HeatPumpBootloader C ASM)
set(CMAKE_C_STANDARD 11)
set(SRCROOT "${CMAKE_CURRENT_LIST_DIR}/../")
set(CMAKE_EXECUTABLE_SUFFIX ".elf")
add_executable(HeatPumpBootloader
  Src/main.c
  "${SRCROOT}/Src/system_stm32f4xx.c"
  "${SRCROOT}/Src/startup_stm32f405xx.S"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal.c"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_cortex.c"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash.c"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_flash_ex.c"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_gpio.c"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc.c"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_rcc_ex.c"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_uart.c"
)
target_include_directories(HeatPumpBootloader PRIVATE
  Inc "${SRCROOT}/Inc" "${SRCROOT}/Drivers/CMSIS/Include"
  "${SRCROOT}/Drivers/CMSIS/Device/ST/STM32F4xx/Include"
  "${SRCROOT}/Drivers/STM32F4xx_HAL_Driver/Inc")
target_compile_definitions(HeatPumpBootloader PRIVATE USE_HAL_DRIVER STM32F405xx)
target_compile_options(HeatPumpBootloader PRIVATE -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=softfp -ffunction-sections -fdata-sections)
target_link_options(HeatPumpBootloader PRIVATE -mcpu=cortex-m4 -mthumb -T${CMAKE_CURRENT_LIST_DIR}/stm32f405_bootloader.ld -Wl,--gc-sections --specs=nano.specs --specs=nosys.specs)
get_filename_component(ARM_BIN "${CMAKE_C_COMPILER}" DIRECTORY)
add_custom_command(TARGET HeatPumpBootloader POST_BUILD COMMAND "${ARM_BIN}/arm-none-eabi-objcopy.exe" -O ihex $<TARGET_FILE:HeatPumpBootloader> ${CMAKE_CURRENT_BINARY_DIR}/HeatPumpBootloader.hex)
