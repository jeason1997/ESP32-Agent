idf_component_register(SRCS "agent.c" "display.c" INCLUDE_DIRS "." REQUIRES esp_driver_usb_serial_jtag esp_wifi nvs_flash esp_http_client mbedtls json esp_timer opus tcp_transport lua)
