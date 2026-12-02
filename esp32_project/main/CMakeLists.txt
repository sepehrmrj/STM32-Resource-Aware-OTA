# See the build system documentation in IDF programming guide
# for more information about component CMakeLists.txt files.

idf_component_register(
    SRCS
        "main.c"
        "wifi_app.c"
        "http_server.c"
        "uart_app.c"
        "ota_transfer.c"
        "ota_protocol.c"
         "telemetry.c"

    INCLUDE_DIRS "."

    REQUIRES
    	esp_driver_gpio
        esp_driver_uart
        esp_wifi
        esp_event
        esp_netif
        esp_http_server
        esp_driver_uart
        nvs_flash
        esp_timer
)