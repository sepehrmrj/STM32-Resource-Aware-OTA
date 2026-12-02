
#ifndef MAIN_UART_APP_H_
#define MAIN_UART_APP_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "esp_err.h"
#include "driver/uart.h"
#include "driver/gpio.h"

// ============================================
// UART Hardware Configuration
// ============================================

// UART peripheral
#define UART_APP_PORT               UART_NUM_2

// ESP32 pins (classic ESP32)
#define UART_APP_TX_PIN             GPIO_NUM_17
#define UART_APP_RX_PIN             GPIO_NUM_16

// Communication settings
#define UART_APP_BAUD_RATE          19200
#define UART_APP_DATA_BITS          UART_DATA_8_BITS
#define UART_APP_PARITY             UART_PARITY_DISABLE
#define UART_APP_STOP_BITS          UART_STOP_BITS_1
#define UART_APP_FLOW_CONTROL       UART_HW_FLOWCTRL_DISABLE

// UART driver buffer sizes
#define UART_APP_RX_BUFFER_SIZE     2048
#define UART_APP_TX_BUFFER_SIZE     2048

// OTA transfer configuration
#define UART_APP_CHUNK_SIZE         1024
#define UART_APP_TIMEOUT_MS         1500
#define UART_APP_MAX_RETRIES        3

// ============================================
// UART Packet Types
// ============================================

// Used later by ota_transfer.c
typedef enum
{
    UART_PACKET_START = 0x01,
    UART_PACKET_DATA  = 0x02,
    UART_PACKET_END   = 0x03,
    UART_PACKET_ACK   = 0x06,
    UART_PACKET_NACK  = 0x15

} uart_packet_type_t;

// ============================================
// Public Functions
// ============================================

// Initialize UART driver
esp_err_t uart_app_init(void);

// Deinitialize UART driver
esp_err_t uart_app_deinit(void);

// Check whether UART is initialized
bool uart_app_is_initialized(void);

// Send raw bytes to STM32
esp_err_t uart_app_send(
    const uint8_t *data,
    size_t length
);

// Receive bytes from STM32
// Returns bytes received or -1 on error
int uart_app_receive(
    uint8_t *buffer,
    size_t buffer_size,
    uint32_t timeout_ms
);

// Wait for UART transmission to finish
esp_err_t uart_app_wait_tx_done(
    uint32_t timeout_ms
);

// Clear unread UART RX data
esp_err_t uart_app_flush_rx(void);

#endif /* MAIN_UART_APP_H_ */
