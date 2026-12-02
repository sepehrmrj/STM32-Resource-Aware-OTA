
#ifndef MAIN_HTTP_SERVER_H_
#define MAIN_HTTP_SERVER_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_http_server.h"

// HTTP server configuration
#define HTTP_SERVER_PORT             80
#define HTTP_SERVER_MAX_URI_HANDLERS 8

// HTTP endpoints
#define HTTP_SERVER_ROOT_URI         "/"
#define HTTP_SERVER_UPLOAD_URI       "/upload"
#define HTTP_SERVER_STATUS_URI       "/status"

// Maximum firmware image size (1 MB)
// Must be adjusted to match STM32 Flash layout
#define HTTP_SERVER_MAX_FW_SIZE      (1024U * 1024U)

// Firmware receive buffer
#define HTTP_SERVER_BUFFER_SIZE      1024

// Maximum consecutive socket receive timeouts
#define HTTP_SERVER_MAX_RX_TIMEOUTS  5

// Upload status
typedef enum
{
    HTTP_UPLOAD_IDLE = 0,
    HTTP_UPLOAD_IN_PROGRESS,
    HTTP_UPLOAD_COMPLETED,
    HTTP_UPLOAD_FAILED

} http_upload_status_t;

// Called before firmware reception begins
typedef esp_err_t (*http_firmware_start_callback_t)(
    size_t firmware_size
);

// Called for each received firmware chunk
typedef esp_err_t (*http_firmware_data_callback_t)(
    const uint8_t *data,
    size_t length
);

// Called after all firmware bytes are processed
typedef esp_err_t (*http_firmware_finish_callback_t)(void);

// Called when an upload fails after starting
typedef void (*http_firmware_abort_callback_t)(void);

// Start HTTP server
esp_err_t http_server_start(void);

// Stop HTTP server
esp_err_t http_server_stop(void);

// Return HTTP server handle
httpd_handle_t http_server_get_handle(void);

// Return current upload status
http_upload_status_t http_server_get_upload_status(void);

// Register OTA transfer callbacks
void http_server_register_callbacks(
    http_firmware_start_callback_t start_callback,
    http_firmware_data_callback_t data_callback,
    http_firmware_finish_callback_t finish_callback
);

// Optional failure cleanup callback
void http_server_register_abort_callback(
    http_firmware_abort_callback_t abort_callback
);

#endif /* MAIN_HTTP_SERVER_H_ */
