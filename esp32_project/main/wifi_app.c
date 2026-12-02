/*
 * wifi_app.c
 *
 *  Created on: 24-Oct-2026
 *      Author: USER
 */




 
 #include "wifi_app.h"

 #include <string.h>

 #include "esp_event.h"
 #include "esp_log.h"
 #include "nvs_flash.h"

 static const char *TAG = "WIFI_APP";

 // Private variables
 static esp_netif_t *wifi_ap_netif = NULL;
 static wifi_config_t wifi_ap_config;
 static bool wifi_ap_running = false;

 static wifi_connected_event_callback_t wifi_callback = NULL;

 // Wi-Fi event handler
 static void wifi_event_handler(
     void *arg,
     esp_event_base_t event_base,
     int32_t event_id,
     void *event_data)
 {
     if (event_base != WIFI_EVENT) {
         return;
     }

     switch (event_id)
     {
         case WIFI_EVENT_AP_START:
             wifi_ap_running = true;
             ESP_LOGI(TAG, "Wi-Fi Access Point started");
             break;

         case WIFI_EVENT_AP_STOP:
             wifi_ap_running = false;
             ESP_LOGI(TAG, "Wi-Fi Access Point stopped");
             break;

         case WIFI_EVENT_AP_STACONNECTED:
         {
             wifi_event_ap_staconnected_t *event =
                 (wifi_event_ap_staconnected_t *)event_data;

             ESP_LOGI(TAG,
                      "Client connected, AID: %d",
                      event->aid);

             if (wifi_callback != NULL) {
                 wifi_callback();
             }
             break;
         }

         case WIFI_EVENT_AP_STADISCONNECTED:
         {
             wifi_event_ap_stadisconnected_t *event =
                 (wifi_event_ap_stadisconnected_t *)event_data;

             ESP_LOGI(TAG,
                      "Client disconnected, AID: %d",
                      event->aid);
             break;
         }

         default:
             break;
     }
 }

 // Initialize and start the Access Point
 esp_err_t wifi_app_start(void)
 {
     esp_err_t err;

     if (wifi_ap_netif != NULL) {
         return ESP_ERR_INVALID_STATE;
     }

     // Initialize NVS
     err = nvs_flash_init();

     if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
         err == ESP_ERR_NVS_NEW_VERSION_FOUND)
     {
         ESP_ERROR_CHECK(nvs_flash_erase());
         err = nvs_flash_init();
     }

     if (err != ESP_OK) {
         return err;
     }

     // Initialize TCP/IP stack
     ESP_ERROR_CHECK(esp_netif_init());

     // Create default event loop
     ESP_ERROR_CHECK(esp_event_loop_create_default());

     // Create AP network interface
     wifi_ap_netif = esp_netif_create_default_wifi_ap();

     if (wifi_ap_netif == NULL) {
         return ESP_FAIL;
     }

     // Initialize Wi-Fi driver
     wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
     ESP_ERROR_CHECK(esp_wifi_init(&cfg));

     // Register Wi-Fi event handler
     ESP_ERROR_CHECK(
         esp_event_handler_register(
             WIFI_EVENT,
             ESP_EVENT_ANY_ID,
             &wifi_event_handler,
             NULL
         )
     );

     // Configure Access Point
     memset(&wifi_ap_config, 0, sizeof(wifi_ap_config));

     strcpy((char *)wifi_ap_config.ap.ssid, WIFI_AP_SSID);
     strcpy((char *)wifi_ap_config.ap.password, WIFI_AP_PASSWORD);

     wifi_ap_config.ap.ssid_len = strlen(WIFI_AP_SSID);
     wifi_ap_config.ap.channel = WIFI_AP_CHANNEL;
     wifi_ap_config.ap.max_connection = WIFI_AP_MAX_CONNECTIONS;
     wifi_ap_config.ap.ssid_hidden = WIFI_AP_SSID_HIDDEN;
     wifi_ap_config.ap.beacon_interval = WIFI_AP_BEACON_INTERVAL;
     wifi_ap_config.ap.authmode = WIFI_AUTH_WPA2_PSK;

     // Set Wi-Fi mode to Access Point
     ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));

     // Apply AP configuration
     ESP_ERROR_CHECK(
         esp_wifi_set_config(
             WIFI_IF_AP,
             &wifi_ap_config
         )
     );

     // Start Wi-Fi
     ESP_ERROR_CHECK(esp_wifi_start());

     ESP_LOGI(TAG, "SSID: %s", WIFI_AP_SSID);
     ESP_LOGI(TAG, "Password: %s", WIFI_AP_PASSWORD);
     ESP_LOGI(TAG, "AP IP: %s", WIFI_AP_IP);

     return ESP_OK;
 }

 // Stop the Access Point
 esp_err_t wifi_app_stop(void)
 {
     if (!wifi_ap_running) {
         return ESP_ERR_INVALID_STATE;
     }

     return esp_wifi_stop();
 }

 // Return the AP network interface
 esp_netif_t *wifi_app_get_netif(void)
 {
     return wifi_ap_netif;
 }

 // Return current Wi-Fi configuration
 const wifi_config_t *wifi_app_get_wifi_config(void)
 {
     return &wifi_ap_config;
 }

 // Check AP status
 bool wifi_app_is_running(void)
 {
     return wifi_ap_running;
 }

 // Register client connection callback
 void wifi_app_set_callback(
     wifi_connected_event_callback_t callback)
 {
     wifi_callback = callback;
 }
