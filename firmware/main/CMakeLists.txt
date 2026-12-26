idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "."
                    PRIV_REQUIRES ecran buzzer motor scanner sensor
                    REQUIRES espressif__cjson wifi_manager nvs_flash mqtt esp_timer)
