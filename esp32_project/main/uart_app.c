/*
 * uart_app.c
 *
 *  Created on: 25-Oct-2026
 *      Author: USER
 */




 
 #include "uart_app.h"

 #include "freertos/FreeRTOS.h"
 #include "freertos/task.h"

 #include "esp_log.h"

 static const char *TAG = "UART_APP";

 // UART driver initialization state
 static bool uart_initialized = false;


 // ============================================
 // Initialize UART
 // ============================================

 esp_err_t uart_app_init(void)
 {
     if (uart_initialized)
     {
         ESP_LOGW(TAG, "UART already initialized");
         return ESP_OK;
     }

     // UART configuration
     uart_config_t uart_config = {
         .baud_rate = UART_APP_BAUD_RATE,
         .data_bits = UART_APP_DATA_BITS,
         .parity = UART_APP_PARITY,
         .stop_bits = UART_APP_STOP_BITS,
         .flow_ctrl = UART_APP_FLOW_CONTROL,
         .source_clk = UART_SCLK_DEFAULT
     };

     // Install UART driver
     esp_err_t err = uart_driver_install(
         UART_APP_PORT,
         UART_APP_RX_BUFFER_SIZE,
         UART_APP_TX_BUFFER_SIZE,
         0,
         NULL,
         0
     );

     if (err != ESP_OK)
     {
         ESP_LOGE(TAG, "UART driver installation failed");
         return err;
     }

     // Configure baud rate, data bits, etc.
     err = uart_param_config(
         UART_APP_PORT,
         &uart_config
     );

     if (err != ESP_OK)
     {
         ESP_LOGE(TAG, "UART configuration failed");
         goto init_failed;
     }

     // Assign TX and RX GPIO pins
     err = uart_set_pin(
         UART_APP_PORT,
         UART_APP_TX_PIN,
         UART_APP_RX_PIN,
         UART_PIN_NO_CHANGE,
         UART_PIN_NO_CHANGE
     );

     if (err != ESP_OK)
     {
         ESP_LOGE(TAG, "UART pin assignment failed");
         goto init_failed;
     }

     uart_initialized = true;

     ESP_LOGI(TAG, "UART initialized");
     ESP_LOGI(TAG, "Port: UART2");
     ESP_LOGI(TAG, "Baud rate: %d", UART_APP_BAUD_RATE);
     ESP_LOGI(TAG, "TX pin: GPIO%d", UART_APP_TX_PIN);
     ESP_LOGI(TAG, "RX pin: GPIO%d", UART_APP_RX_PIN);

     return ESP_OK;

 init_failed:

     uart_driver_delete(UART_APP_PORT);
     return err;
 }


 // ============================================
 // Deinitialize UART
 // ============================================

 esp_err_t uart_app_deinit(void)
 {
     if (!uart_initialized)
     {
         return ESP_ERR_INVALID_STATE;
     }

     esp_err_t err = uart_driver_delete(UART_APP_PORT);

     if (err == ESP_OK)
     {
         uart_initialized = false;
         ESP_LOGI(TAG, "UART deinitialized");
     }

     return err;
 }


 // ============================================
 // Check UART Status
 // ============================================

 bool uart_app_is_initialized(void)
 {
     return uart_initialized;
 }


 // ============================================
 // Send Data to STM32
 // ============================================

 esp_err_t uart_app_send(
     const uint8_t *data,
     size_t length)
 {
     if (!uart_initialized)
     {
         ESP_LOGE(TAG, "UART not initialized");
         return ESP_ERR_INVALID_STATE;
     }

     if (data == NULL || length == 0)
     {
         return ESP_ERR_INVALID_ARG;
     }

     // Queue data for transmission
     int bytes_written = uart_write_bytes(
         UART_APP_PORT,
         data,
         length
     );

     if (bytes_written < 0 ||
         (size_t)bytes_written != length)
     {
         ESP_LOGE(TAG, "UART transmission failed");
         return ESP_FAIL;
     }

     return ESP_OK;
 }


 // ============================================
 // Receive Data from STM32
 // ============================================

 int uart_app_receive(
     uint8_t *buffer,
     size_t buffer_size,
     uint32_t timeout_ms)
 {
     if (!uart_initialized)
     {
         ESP_LOGE(TAG, "UART not initialized");
         return -1;
     }

     if (buffer == NULL || buffer_size == 0)
     {
         return -1;
     }

     // Convert milliseconds to FreeRTOS ticks
     TickType_t timeout_ticks = pdMS_TO_TICKS(timeout_ms);

     // Read UART data
     int received = uart_read_bytes(
         UART_APP_PORT,
         buffer,
         buffer_size,
         timeout_ticks
     );

     if (received < 0)
     {
         ESP_LOGE(TAG, "UART receive error");
         return -1;
     }

     return received;
 }


 // ============================================
 // Wait for Transmission Completion
 // ============================================

 esp_err_t uart_app_wait_tx_done(
     uint32_t timeout_ms)
 {
     if (!uart_initialized)
     {
         return ESP_ERR_INVALID_STATE;
     }

     return uart_wait_tx_done(
         UART_APP_PORT,
         pdMS_TO_TICKS(timeout_ms)
     );
 }


 // ============================================
 // Clear UART RX Buffer
 // ============================================

 esp_err_t uart_app_flush_rx(void)
 {
     if (!uart_initialized)
     {
         return ESP_ERR_INVALID_STATE;
     }

     return uart_flush_input(UART_APP_PORT);
 }
