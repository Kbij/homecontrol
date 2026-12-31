idf_component_register(
    SRCS "console.cpp" "hostname.cpp" "main.cpp" "server_connection.cpp" "update.cpp" "wifi.cpp"
    INCLUDE_DIRS "."
    PRIV_REQUIRES app_update ds18b20 esp_app_format esp_driver_gpio esp_driver_usb_serial_jtag esp_event
                  esp_http_server esp_netif esp_timer esp_wifi json lwip nvs_flash)
