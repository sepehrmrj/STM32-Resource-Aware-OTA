
#include <stdio.h>

#include "esp_err.h"
#include "esp_log.h"

#include "wifi_app.h"
#include "http_server.h"
#include "uart_app.h"
#include "ota_transfer.h"
#include "ota_protocol.h"
#include "telemetry.h"

// ============================================
// Application Configuration
// ============================================

static const char *TAG = "ESP32_OTA_MAIN";

// ============================================
// Main Application
// ============================================

void app_main(void)
{
    ESP_LOGI(TAG, "================================");
    ESP_LOGI(TAG, "ESP32 OTA Gateway Starting");
    ESP_LOGI(TAG, "================================");

    // ----------------------------------------
    // Step 1: Initialize telemetry
    // ----------------------------------------

    ESP_LOGI(TAG, "Initializing telemetry...");

    ESP_ERROR_CHECK(telemetry_init());

    ESP_LOGI(TAG, "Telemetry initialized");

    // ----------------------------------------
    // Step 2: Initialize UART
    // ----------------------------------------

    ESP_LOGI(TAG, "Initializing UART...");

    ESP_ERROR_CHECK(uart_app_init());

    ESP_LOGI(
        TAG,
        "UART initialized: baud rate = %d",
        UART_APP_BAUD_RATE
    );

    // ----------------------------------------
    // Step 3: Initialize OTA transfer
    // ----------------------------------------

    ESP_LOGI(TAG, "Initializing OTA transfer...");

    ESP_ERROR_CHECK(ota_transfer_init());

    ESP_LOGI(TAG, "OTA transfer initialized");

    // ----------------------------------------
    // Step 4: Register HTTP OTA callbacks
    // ----------------------------------------

    ESP_LOGI(TAG, "Registering OTA callbacks...");

    http_server_register_callbacks(
        ota_transfer_start,
        ota_transfer_data,
        ota_transfer_finish
    );

    http_server_register_abort_callback(
        ota_transfer_abort
    );

    ESP_LOGI(TAG, "OTA callbacks registered");

    // ----------------------------------------
    // Step 5: Start Wi-Fi Access Point
    // ----------------------------------------

    ESP_LOGI(TAG, "Starting Wi-Fi Access Point...");

    ESP_ERROR_CHECK(wifi_app_start());

    ESP_LOGI(TAG, "Wi-Fi AP start requested");

    // ----------------------------------------
    // Step 6: Start HTTP server
    // ----------------------------------------

    ESP_LOGI(TAG, "Starting HTTP server...");

    ESP_ERROR_CHECK(http_server_start());

    ESP_LOGI(TAG, "HTTP server initialized");

    // ----------------------------------------
    // Step 7: Application ready
    // ----------------------------------------

    ESP_LOGI(TAG, "================================");
    ESP_LOGI(TAG, "ESP32 OTA Gateway Ready");
    ESP_LOGI(TAG, "================================");

    ESP_LOGI(
        TAG,
        "Wi-Fi SSID: %s",
        WIFI_AP_SSID
    );

    ESP_LOGI(
        TAG,
        "Gateway IP: %s",
         WIFI_AP_IP
    );

    ESP_LOGI(
        TAG,
        "HTTP Port: %d",
        HTTP_SERVER_PORT
    );

    ESP_LOGI(
        TAG,
        "Upload endpoint: %s",
        HTTP_SERVER_UPLOAD_URI
    );

    ESP_LOGI(
        TAG,
        "UART TX GPIO: %d",
        UART_APP_TX_PIN
    );

    ESP_LOGI(
        TAG,
        "UART RX GPIO: %d",
        UART_APP_RX_PIN
    );

    ESP_LOGI(TAG, "Waiting for firmware uploads...");
}
