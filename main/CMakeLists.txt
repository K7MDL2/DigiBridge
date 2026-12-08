idf_component_register(SRCS "main.cpp" "audio_capture.cpp" "tci_rx.cpp" "web_ui.cpp" "icom_lan.cpp"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES usb esp_driver_gpio esp_driver_uart esp_timer esp_wifi esp_event
                                     esp_netif nvs_flash esp_http_server mbedtls)
