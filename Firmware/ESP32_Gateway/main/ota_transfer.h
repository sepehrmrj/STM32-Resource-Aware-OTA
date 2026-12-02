
#ifndef MAIN_OTA_TRANSFER_H_
#define MAIN_OTA_TRANSFER_H_

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "esp_err.h"
#include "uart_app.h"

// Protocol constants


#define OTA_CHUNK_SIZE           UART_APP_CHUNK_SIZE
#define OTA_ACK_TIMEOUT_MS       UART_APP_TIMEOUT_MS
#define OTA_MAX_RETRIES          UART_APP_MAX_RETRIES

// Maximum firmware size: must match HTTP limit
#define OTA_MAX_FIRMWARE_SIZE    (1024U * 1024U)

// Packet header: 12 bytes, serialized explicitly
#define OTA_HEADER_SIZE          12U
#define OTA_CRC_SIZE             4U

// OTA transfer states
typedef enum
{
    OTA_STATE_IDLE = 0,
    OTA_STATE_STARTED,
    OTA_STATE_TRANSFERRING,
    OTA_STATE_COMPLETED,
    OTA_STATE_FAILED
} ota_transfer_state_t;

// Transfer statistics
typedef struct
{
    size_t firmware_size;
    size_t bytes_transferred;
    uint32_t packets_sent;
    uint32_t retries;
    uint64_t uart_bytes_sent;
    uint64_t uart_bytes_received;
    uint32_t firmware_crc32;
    uint64_t start_time_us;
    uint64_t end_time_us;

    // STM32 installation benchmark report (33-byte UART STATUS message)
    bool stm32_report_received;
    uint32_t stm32_final_status;
    uint32_t stm32_update_ms;
    uint32_t stm32_install_ms;
    uint32_t stm32_flash_erase_ms;
    uint32_t stm32_flash_write_ms;
    uint32_t stm32_flash_program_bytes;
    uint32_t stm32_flash_sectors_requested;
	uint32_t stm32_static_ram_bytes;
	uint32_t stm32_peak_heap_bytes;
	uint32_t stm32_peak_stack_bytes;
} ota_transfer_stats_t;

/* Send one 1024-byte read-only probe; returns elapsed microseconds and retry count. */
esp_err_t ota_transfer_probe(const uint8_t *data, size_t length,
                             uint64_t *elapsed_us, uint32_t *retries);

// Initialize transfer module
esp_err_t ota_transfer_init(void);

/* Must be configured before ota_transfer_start. Method 0..3. */
esp_err_t ota_transfer_configure(uint8_t method, uint32_t output_size,
                                 uint32_t output_crc, uint32_t base_crc);

// HTTP callback: start firmware transfer
esp_err_t ota_transfer_start(size_t firmware_size);

// HTTP callback: forward firmware bytes
esp_err_t ota_transfer_data(
    const uint8_t *data,
    size_t length
);

// HTTP callback: finish transfer
esp_err_t ota_transfer_finish(void);

// HTTP callback: abort failed transfer
void ota_transfer_abort(void);

// Read transfer state
ota_transfer_state_t ota_transfer_get_state(void);

// Read statistics
ota_transfer_stats_t ota_transfer_get_stats(void);

#endif /* MAIN_OTA_TRANSFER_H_ */
