#ifndef MAIN_WIFI_APP_H_
#define MAIN_WIFI_APP_H_

#include <stdint.h>
#include <stdbool.h>

#include "esp_err.h"
#include "esp_netif.h"
#include "esp_wifi.h"

// Wi-Fi Access Point configuration
#define WIFI_AP_SSID               "ESP32_OTA"
#define WIFI_AP_PASSWORD           "password123"
#define WIFI_AP_CHANNEL            1
#define WIFI_AP_MAX_CONNECTIONS    4
#define WIFI_AP_SSID_HIDDEN        0
#define WIFI_AP_BEACON_INTERVAL    100

// Default ESP-IDF Access Point IP: 192.168.4.1
#define WIFI_AP_IP                 "192.168.4.1"

// Wi-Fi application event messages
typedef enum
{
    WIFI_APP_MSG_AP_STARTED = 0,
    WIFI_APP_MSG_CLIENT_CONNECTED,
    WIFI_APP_MSG_CLIENT_DISCONNECTED,
    WIFI_APP_MSG_AP_STOPPED

} wifi_app_message_e;

// Message structure
typedef struct
{
    wifi_app_message_e msgID;

} wifi_app_queue_message_t;

// Callback type
typedef void (*wifi_connected_event_callback_t)(void);

// Initialize and start the Wi-Fi Access Point
esp_err_t wifi_app_start(void);

// Stop the Wi-Fi Access Point
esp_err_t wifi_app_stop(void);

// Get the Access Point network interface
esp_netif_t *wifi_app_get_netif(void);

// Get the Wi-Fi configuration
const wifi_config_t *wifi_app_get_wifi_config(void);

// Check whether the Access Point is running
bool wifi_app_is_running(void);

// Register a callback for client connections
void wifi_app_set_callback(
    wifi_connected_event_callback_t callback
);

#endif /* MAIN_WIFI_APP_H_ */