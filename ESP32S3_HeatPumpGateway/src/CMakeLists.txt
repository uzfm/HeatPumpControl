idf_component_register(
    SRCS "main.c" "boot_guard.c" "telemetry.c" "uart_transport.c" "stm32_flash.c" "stm32_pins.c" "storage.c" "daily_log.c"
         "clock_service.c" "history.c" "history_csv.c" "measurement_decode.c" "calibration.c" "ota_update.c" "dashboard_config.c" "stream_config.c" "flow_config.c" "device_access.c"
    INCLUDE_DIRS "." "../private"
    PRIV_REQUIRES esp_wifi esp_event esp_http_server esp_https_server esp_netif esp_system
                  nvs_flash esp_timer fatfs sdmmc esp_driver_sdmmc
                  esp_driver_uart esp_driver_rmt lwip json app_update bootloader_support esp_http_client mbedtls
)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_DIR}/src/dashboard.js")
configure_file("${PROJECT_DIR}/src/index.html" "${CMAKE_BINARY_DIR}/index.html" COPYONLY)
configure_file("${PROJECT_DIR}/src/manifest.json" "${CMAKE_BINARY_DIR}/manifest.json" COPYONLY)
configure_file("${PROJECT_DIR}/src/settings.html" "${CMAKE_BINARY_DIR}/settings.html" COPYONLY)
configure_file("${PROJECT_DIR}/src/sd.html" "${CMAKE_BINARY_DIR}/sd.html" COPYONLY)
execute_process(COMMAND ${CMAKE_COMMAND} -D DATA_FILE=${CMAKE_BINARY_DIR}/index.html -D SOURCE_FILE=${CMAKE_BINARY_DIR}/index.html.S -D FILE_TYPE=TEXT -P ${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake)
execute_process(COMMAND ${CMAKE_COMMAND} -D DATA_FILE=${CMAKE_BINARY_DIR}/manifest.json -D SOURCE_FILE=${CMAKE_BINARY_DIR}/manifest.json.S -D FILE_TYPE=TEXT -P ${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake)
execute_process(COMMAND ${CMAKE_COMMAND} -D DATA_FILE=${CMAKE_BINARY_DIR}/settings.html -D SOURCE_FILE=${CMAKE_BINARY_DIR}/settings.html.S -D FILE_TYPE=TEXT -P ${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake)
execute_process(COMMAND ${CMAKE_COMMAND} -D DATA_FILE=${CMAKE_BINARY_DIR}/sd.html -D SOURCE_FILE=${CMAKE_BINARY_DIR}/sd.html.S -D FILE_TYPE=TEXT -P ${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_BINARY_DIR}/index.html" TEXT)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_BINARY_DIR}/manifest.json" TEXT)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_BINARY_DIR}/settings.html" TEXT)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_BINARY_DIR}/sd.html" TEXT)


configure_file("${PROJECT_DIR}/src/dashboard.js" "${CMAKE_BINARY_DIR}/dashboard.js" COPYONLY)
execute_process(COMMAND ${CMAKE_COMMAND} -D DATA_FILE=${CMAKE_BINARY_DIR}/dashboard.js -D SOURCE_FILE=${CMAKE_BINARY_DIR}/dashboard.js.S -D FILE_TYPE=TEXT -P ${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_BINARY_DIR}/dashboard.js" TEXT)

foreach(ASSET device_tls.pem device_tls.key.pem device_ca.pem)
  configure_file("${PROJECT_DIR}/private/${ASSET}" "${CMAKE_BINARY_DIR}/${ASSET}" COPYONLY)
  execute_process(COMMAND ${CMAKE_COMMAND} -D DATA_FILE=${CMAKE_BINARY_DIR}/${ASSET} -D SOURCE_FILE=${CMAKE_BINARY_DIR}/${ASSET}.S -D FILE_TYPE=TEXT -P ${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake)
  target_add_binary_data(${COMPONENT_LIB} "${CMAKE_BINARY_DIR}/${ASSET}" TEXT)
endforeach()
configure_file("${PROJECT_DIR}/src/access.html" "${CMAKE_BINARY_DIR}/access.html" COPYONLY)
execute_process(COMMAND ${CMAKE_COMMAND} -D DATA_FILE=${CMAKE_BINARY_DIR}/access.html -D SOURCE_FILE=${CMAKE_BINARY_DIR}/access.html.S -D FILE_TYPE=TEXT -P ${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_BINARY_DIR}/access.html" TEXT)

configure_file("${PROJECT_DIR}/src/local_settings.html" "${CMAKE_BINARY_DIR}/local_settings.html" COPYONLY)
execute_process(COMMAND ${CMAKE_COMMAND} -D DATA_FILE=${CMAKE_BINARY_DIR}/local_settings.html -D SOURCE_FILE=${CMAKE_BINARY_DIR}/local_settings.html.S -D FILE_TYPE=TEXT -P ${IDF_PATH}/tools/cmake/scripts/data_file_embed_asm.cmake)
target_add_binary_data(${COMPONENT_LIB} "${CMAKE_BINARY_DIR}/local_settings.html" TEXT)
