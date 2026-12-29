idf_component_register(SRCS "halodial_main.c"
                            "hal_board.c"
                            "halodial_net.c"
                            "halodial_ui.c"
                            "halodial_wiz.c"
                            "halodial_hid.c"
                            "halodial_web.c"
                            "halodial_photos.c"
                       INCLUDE_DIRS "." "../boards"
                       REQUIRES esp_lcd esp_driver_i2c esp_driver_ledc esp_driver_gpio
                                esp_timer nvs_flash esp_wifi esp_netif esp_event
                                esp_http_server esp_http_client json mbedtls lwip spiffs)
