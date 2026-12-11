
idf_component_register(
    SRCS
        "main.c"
        "mpu6050.c"
        "wifi_ap.c"
        "web_server.c"

    INCLUDE_DIRS
        "."

    REQUIRES
        nvs_flash
        esp_wifi
        esp_event
        esp_netif
        esp_http_server
        esp_driver_i2c
        esp_timer
)
