/*
* http_server.c
*
*  Created on: 25-Oct-2026
*      Author: USER
*/


#include "http_server.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_timer.h"
#include "esp_log.h"
#include "ota_transfer.h"
static const char *TAG = "HTTP_SERVER";

// HTTP server instance
static httpd_handle_t server = NULL;

// Upload state
static http_upload_status_t upload_status = HTTP_UPLOAD_IDLE;
static bool upload_active = false;

// OTA callbacks
static http_firmware_start_callback_t start_cb = NULL;
static http_firmware_data_callback_t data_cb = NULL;
static http_firmware_finish_callback_t finish_cb = NULL;
static http_firmware_abort_callback_t abort_cb = NULL;


// --------------------------------------------------
// GET /
// Simple status page
// --------------------------------------------------

static esp_err_t root_handler(httpd_req_t *req)
{
    const char *html =
        "<!DOCTYPE html>"
        "<html>"
        "<head>"
        "<meta charset='UTF-8'>"
        "<title>ESP32 OTA Gateway</title>"
        "</head>"
        "<body>"
        "<h2>ESP32 OTA Gateway</h2>"
        "<p>HTTP server is running.</p>"
        "<p>Upload STM32 firmware using POST /upload.</p>"
        "<p>Send the raw .bin file as the request body.</p>"
        "<p>Check upload status at GET /status.</p>"
        "</body>"
        "</html>";

    httpd_resp_set_type(req, "text/html");

    return httpd_resp_sendstr(req, html);
}


// --------------------------------------------------
// GET /status
// Return current upload status
// --------------------------------------------------

static esp_err_t status_handler(httpd_req_t *req)
{
    const char *status_text = "unknown";

    switch (upload_status)
    {
        case HTTP_UPLOAD_IDLE:
            status_text = "idle";
            break;

        case HTTP_UPLOAD_IN_PROGRESS:
            status_text = "in_progress";
            break;

        case HTTP_UPLOAD_COMPLETED:
            status_text = "completed";
            break;

        case HTTP_UPLOAD_FAILED:
            status_text = "failed";
            break;

        default:
            break;
    }

    char response[96];

    snprintf(
        response,
        sizeof(response),
        "{\"upload_status\":\"%s\"}",
        status_text
    );

    httpd_resp_set_type(req, "application/json");

    return httpd_resp_sendstr(req, response);
}



// --------------------------------------------------
// POST /upload
//
// Receives raw binary firmware.
//
// The HTTP body must contain firmware bytes,
// not multipart/form-data.
//
// Data is forwarded to the OTA module in chunks.
// --------------------------------------------------

static esp_err_t upload_handler(httpd_req_t *req)
{
    uint8_t buffer[HTTP_SERVER_BUFFER_SIZE];
	static char benchmark_response[768];
    size_t firmware_size;
    size_t total_received = 0;

    unsigned int timeout_count = 0;
    bool transfer_started = false;

    esp_err_t err;

    // Reject overlapping uploads
    if (upload_active)
    {
	httpd_resp_set_status(req, "409 Conflict");

	httpd_resp_sendstr(
	    req,
	    "Upload already in progress"
	);

        return ESP_FAIL;
    }

    // Validate Content-Length
    if (req->content_len <= 0 ||
        (size_t)req->content_len > HTTP_SERVER_MAX_FW_SIZE)
    {
        upload_status = HTTP_UPLOAD_FAILED;

        httpd_resp_send_err(
            req,
            HTTPD_400_BAD_REQUEST,
            "Invalid firmware size"
        );

        return ESP_FAIL;
    }

    // Check OTA callbacks
    if (start_cb == NULL ||
        data_cb == NULL ||
        finish_cb == NULL)
    {
        upload_status = HTTP_UPLOAD_FAILED;

        httpd_resp_send_err(
            req,
            HTTPD_500_INTERNAL_SERVER_ERROR,
            "OTA callbacks not registered"
        );

        return ESP_FAIL;
    }

    /* Required metadata. No implicit FULL default: avoid accidental installs. */
    char method_buf[12]={0}, size_buf[20]={0}, crc_buf[20]={0}, base_buf[20]={0};
    if (httpd_req_get_hdr_value_str(req,"X-OTA-Method",method_buf,sizeof(method_buf))!=ESP_OK ||
        httpd_req_get_hdr_value_str(req,"X-OTA-Output-Size",size_buf,sizeof(size_buf))!=ESP_OK ||
        httpd_req_get_hdr_value_str(req,"X-OTA-Output-CRC",crc_buf,sizeof(crc_buf))!=ESP_OK ||
        httpd_req_get_hdr_value_str(req,"X-OTA-Base-CRC",base_buf,sizeof(base_buf))!=ESP_OK) {
        httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Missing OTA metadata headers");
        return ESP_FAIL;
    }
    unsigned long method=strtoul(method_buf,NULL,0), output_size=strtoul(size_buf,NULL,0);
    unsigned long output_crc=strtoul(crc_buf,NULL,0), base_crc=strtoul(base_buf,NULL,0);
    if (ota_transfer_configure((uint8_t)method,(uint32_t)output_size,
            (uint32_t)output_crc,(uint32_t)base_crc)!=ESP_OK || method>3) {
        httpd_resp_send_err(req,HTTPD_400_BAD_REQUEST,"Invalid OTA metadata");
        return ESP_FAIL;
    }

    firmware_size = (size_t)req->content_len;

    upload_active = true;
    upload_status = HTTP_UPLOAD_IN_PROGRESS;
 int64_t upload_start_us = esp_timer_get_time();

    ESP_LOGI(
        TAG,
        "Starting firmware upload: %u bytes",
        (unsigned int)firmware_size
    );

    // Tell OTA module to prepare for transfer
    err = start_cb(firmware_size);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "OTA start callback failed");
        goto upload_failed;
    }

    transfer_started = true;

    // Receive firmware in chunks
    while (total_received < firmware_size)
    {
        size_t remaining = firmware_size - total_received;

        size_t bytes_to_read =
            (remaining < sizeof(buffer))
                ? remaining
                : sizeof(buffer);

        int received = httpd_req_recv(
            req,
            (char *)buffer,
            bytes_to_read
        );

        // Handle socket timeout
        if (received == HTTPD_SOCK_ERR_TIMEOUT)
        {
            timeout_count++;

            if (timeout_count >= HTTP_SERVER_MAX_RX_TIMEOUTS)
            {
                ESP_LOGE(TAG, "Too many receive timeouts");
                goto upload_failed;
            }

            continue;
        }

        if (received <= 0)
        {
            ESP_LOGE(TAG, "HTTP receive failed: %d", received);
            goto upload_failed;
        }

        timeout_count = 0;

        // Forward chunk to OTA transfer module
        err = data_cb(buffer, (size_t)received);

        if (err != ESP_OK)
        {
            ESP_LOGE(TAG, "OTA data callback failed");
            goto upload_failed;
        }

        total_received += (size_t)received;

        ESP_LOGI(
            TAG,
            "Firmware received: %u / %u bytes",
            (unsigned int)total_received,
            (unsigned int)firmware_size
        );
    }

    // Tell OTA module that all bytes were received
    err = finish_cb();

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "OTA finish callback failed");
        goto upload_failed;
    }

    // Upload successful
    upload_status = HTTP_UPLOAD_COMPLETED;
    upload_active = false;
 int64_t upload_duration_us =
     esp_timer_get_time() - upload_start_us;

 ESP_LOGI(TAG, "HTTP upload duration: %lld us",
          (long long)upload_duration_us);

 ESP_LOGI(TAG, "HTTP firmware bytes: %u",
          (unsigned int)total_received);
		  
    ESP_LOGI(TAG, "Firmware transfer completed");

	
	ota_transfer_stats_t stats = ota_transfer_get_stats();



	snprintf(
	    benchmark_response,
	    sizeof(benchmark_response),
	    "{\"status\":\"success\","
	    "\"firmware_bytes\":%u,"
	    "\"packets_sent\":%lu,"
	    "\"retries\":%lu,"
	    "\"uart_bytes_sent\":%llu,"
	    "\"uart_bytes_received\":%llu,"
	    "\"uart_time_us\":%llu,"
	    "\"http_time_us\":%lld,"
	    "\"stm32_update_ms\":%lu,"
	    "\"stm32_install_ms\":%lu,"
	    "\"stm32_flash_erase_ms\":%lu,"
	    "\"stm32_flash_write_ms\":%lu,"
	    "\"stm32_flash_program_bytes\":%lu,"
	    "\"stm32_flash_sectors_requested\":%lu,"
	    "\"stm32_static_ram_bytes\":%lu,"
	    "\"stm32_peak_heap_bytes\":%lu,"
	    "\"stm32_peak_stack_bytes\":%lu}",
	    (unsigned int)stats.firmware_size,
	    (unsigned long)stats.packets_sent,
	    (unsigned long)stats.retries,
	    (unsigned long long)stats.uart_bytes_sent,
	    (unsigned long long)stats.uart_bytes_received,
	    (unsigned long long)(stats.end_time_us - stats.start_time_us),
	    (long long)upload_duration_us,
	    (unsigned long)stats.stm32_update_ms,
	    (unsigned long)stats.stm32_install_ms,
	    (unsigned long)stats.stm32_flash_erase_ms,
	    (unsigned long)stats.stm32_flash_write_ms,
	    (unsigned long)stats.stm32_flash_program_bytes,
	    (unsigned long)stats.stm32_flash_sectors_requested,
	    (unsigned long)stats.stm32_static_ram_bytes,
	    (unsigned long)stats.stm32_peak_heap_bytes,
	    (unsigned long)stats.stm32_peak_stack_bytes
	);

	httpd_resp_set_type(req, "application/json");
	return httpd_resp_sendstr(req, benchmark_response);

upload_failed:

    // Notify OTA module to clean up incomplete transfer
    if (transfer_started && abort_cb != NULL)
    {
        abort_cb();
    }

    upload_status = HTTP_UPLOAD_FAILED;
    upload_active = false;

    ESP_LOGE(TAG, "Firmware upload failed");

    httpd_resp_send_err(
        req,
        HTTPD_500_INTERNAL_SERVER_ERROR,
        "Firmware transfer failed"
    );

    return ESP_OK;
}


/* Read-only 1024-byte probe, independent of /upload. */
static esp_err_t probe_handler(httpd_req_t *req)
{
    if (upload_active || req->content_len != 1024) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "Busy or probe must be exactly 1024 bytes");
        return ESP_FAIL;
    }
    uint8_t payload[1024];
    size_t got = 0;
    int timeouts = 0;
    while (got < sizeof(payload)) {
        int n = httpd_req_recv(req, (char *)payload + got,
                              sizeof(payload) - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
        if (n <= 0) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                                "Probe HTTP receive failed");
            return ESP_FAIL;
        }
        got += (size_t)n;
        timeouts = 0;
    }
    uint64_t elapsed_us = 0;
    uint32_t retries = 0;
    esp_err_t err = ota_transfer_probe(payload, got, &elapsed_us, &retries);
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "STM32 probe failed");
        return ESP_FAIL;
    }
    char response[160];
    snprintf(response, sizeof(response),
             "{\"status\":\"ok\",\"bytes\":1024,\"uart_rtt_us\":%llu,\"retries\":%lu}",
             (unsigned long long)elapsed_us, (unsigned long)retries);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, response);
}

// --------------------------------------------------
// Start HTTP server
// --------------------------------------------------

esp_err_t http_server_start(void)
{
    if (server != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
	config.stack_size = 8192;
    config.server_port = HTTP_SERVER_PORT;
    config.max_uri_handlers = HTTP_SERVER_MAX_URI_HANDLERS;

    // HTTP route: /
    httpd_uri_t root_uri = {
        .uri = HTTP_SERVER_ROOT_URI,
        .method = HTTP_GET,
        .handler = root_handler,
        .user_ctx = NULL
    };

    // HTTP route: /upload
    httpd_uri_t upload_uri = {
        .uri = HTTP_SERVER_UPLOAD_URI,
        .method = HTTP_POST,
        .handler = upload_handler,
        .user_ctx = NULL
    };

    // HTTP route: /status
    httpd_uri_t status_uri = {
        .uri = HTTP_SERVER_STATUS_URI,
        .method = HTTP_GET,
        .handler = status_handler,
        .user_ctx = NULL
    };

    httpd_uri_t probe_uri = {
        .uri = "/probe",
        .method = HTTP_POST,
        .handler = probe_handler,
        .user_ctx = NULL
    };

    // Start HTTP server
    esp_err_t err = httpd_start(&server, &config);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP server start failed");
        return err;
    }

    // Register root handler
    err = httpd_register_uri_handler(server, &root_uri);

    if (err != ESP_OK)
    {
        goto server_failed;
    }

    // Register upload handler
    err = httpd_register_uri_handler(server, &upload_uri);

    if (err != ESP_OK)
    {
        goto server_failed;
    }

    // Register status handler
    err = httpd_register_uri_handler(server, &status_uri);

    if (err != ESP_OK)
    {
        goto server_failed;
    }

    err = httpd_register_uri_handler(server, &probe_uri);
    if (err != ESP_OK) goto server_failed;

    ESP_LOGI(
        TAG,
        "HTTP server started on port %d",
        HTTP_SERVER_PORT
    );

    return ESP_OK;

server_failed:

    ESP_LOGE(TAG, "HTTP URI registration failed");

    httpd_stop(server);
    server = NULL;

    return err;
}


// --------------------------------------------------
// Stop HTTP server
// --------------------------------------------------

esp_err_t http_server_stop(void)
{
    if (server == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (upload_active)
    {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = httpd_stop(server);

    if (err == ESP_OK)
    {
        server = NULL;
        upload_status = HTTP_UPLOAD_IDLE;
    }

    return err;
}


// --------------------------------------------------
// Get HTTP server handle
// --------------------------------------------------

httpd_handle_t http_server_get_handle(void)
{
    return server;
}


// --------------------------------------------------
// Get upload status
// --------------------------------------------------

http_upload_status_t http_server_get_upload_status(void)
{
    return upload_status;
}


// --------------------------------------------------
// Register OTA callbacks
// --------------------------------------------------

void http_server_register_callbacks(
    http_firmware_start_callback_t start_callback,
    http_firmware_data_callback_t data_callback,
    http_firmware_finish_callback_t finish_callback)
{
    start_cb = start_callback;
    data_cb = data_callback;
    finish_cb = finish_callback;
}


// --------------------------------------------------
// Register abort callback
// --------------------------------------------------

void http_server_register_abort_callback(
    http_firmware_abort_callback_t abort_callback)
{
    abort_cb = abort_callback;
}



