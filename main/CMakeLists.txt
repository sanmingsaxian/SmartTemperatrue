idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "."
                    PRIV_REQUIRES
                        driver
                        esp_adc
                        esp_timer
                        esp_wifi
                        esp_netif
                        esp_event
                        esp_http_client
                        nvs_flash
                        ssd1306
)
