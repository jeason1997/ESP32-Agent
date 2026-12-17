idf_component_register(SRCS "agent.c" "display.c" "io.c" INCLUDE_DIRS "." REQUIRES esp_driver_ledc esp_driver_i2c esp_driver_i2s esp_driver_spi esp_driver_uart esp_adc esp_driver_gpio esp_driver_usb_serial_jtag esp_wifi nvs_flash esp_http_client mbedtls json esp_timer opus ogg vad tcp_transport lua esp_driver_tsens esp_netif spi_flash)

target_add_binary_data(${COMPONENT_LIB} "${CMAKE_CURRENT_LIST_DIR}/../.build/index.html.gz" BINARY)

# 通信与命令分发优先节省 Flash，绘图和独立编解码库保留原优化设置。
set_source_files_properties(agent.c PROPERTIES COMPILE_OPTIONS "-Os")
if(AGENT_DIAGNOSTICS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE AGENT_DIAGNOSTICS=1)
endif()
