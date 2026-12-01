# Add sources to executable/library
target_sources(${PROJECT_NAME} PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/syscall.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/sysmem.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/main.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/startup_stm32f405xx.S"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/stm32f4xx_hal_msp.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/stm32f4xx_it.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/system_stm32f4xx.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/oled_sh1107.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/fonts.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/ds18b20.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/Src/protocol.c"
)

file(GLOB STM32_HAL_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/Drivers/STM32F4xx_HAL_Driver/Src/*.c")
list(FILTER STM32_HAL_SOURCES EXCLUDE REGEX ".*_template\\.c$")
target_sources(${PROJECT_NAME} PRIVATE ${STM32_HAL_SOURCES})

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/stm32f405xg_flash.ld" "${CMAKE_CURRENT_BINARY_DIR}" COPYONLY)

set_target_properties(${PROJECT_NAME} PROPERTIES LINK_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/stm32f405xg_flash.ld")
