idf_component_register(SRCS "main.cpp" "audio_capture.cpp" "tci_rx.cpp" "web_ui.cpp" "icom_lan.cpp"
                            "ethernet_network.cpp" "usbip_mode.cpp" "hamlib_spike.cpp" "hamlib_cat_server.cpp"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES usb esp_driver_gpio esp_driver_uart esp_timer esp_wifi esp_event
                                     esp_netif esp_eth nvs_flash esp_http_server mbedtls hamlib)
