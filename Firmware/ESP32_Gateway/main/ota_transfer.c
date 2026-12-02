
/*
 * ota_transfer.c
 * ESP32 OTA Gateway
 */

#include "ota_transfer.h"
#include "ota_protocol.h"

#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "OTA_TRANSFER";

static ota_transfer_state_t state = OTA_STATE_IDLE;
static ota_transfer_stats_t stats;

static uint32_t next_sequence = 0;
static uint32_t running_crc = 0xFFFFFFFFU;

/* Buffer HTTP fragments into aligned UART DATA packets. */
static uint8_t pending_chunk[OTA_CHUNK_SIZE];
static size_t pending_length = 0U;

static esp_err_t send_pending_chunk(void);
static uint8_t configured_method=0;
static uint32_t configured_output_size=0, configured_output_crc=0, configured_base_crc=0;
esp_err_t ota_transfer_configure(uint8_t method, uint32_t output_size,
                                 uint32_t output_crc, uint32_t base_crc) {
    if (method>3 || output_size<8 || output_size>896U*1024U)
        return ESP_ERR_INVALID_ARG;
    configured_method=method; configured_output_size=output_size;
    configured_output_crc=output_crc; configured_base_crc=base_crc;
    return ESP_OK;
}


/*
 * Packet format:
 * START: [HEADER:12][FIRMWARE_SIZE:4][CRC32:4]
 * DATA:  [HEADER:12][PAYLOAD:N][CRC32:4]
 * END:   [HEADER:12][FIRMWARE_CRC32:4][CRC32:4]
 * ACK:   [TYPE:1][SEQUENCE:4]
 *
 * Multibyte fields are little-endian.
 */

static void write_u16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void write_u32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static uint32_t crc32_update(
    uint32_t crc,
    const uint8_t *data,
    size_t length)
{
    for (size_t i = 0; i < length; i++)
    {
        crc ^= data[i];

        for (int bit = 0; bit < 8; bit++)
        {
            crc = (crc >> 1) ^
                ((crc & 1U) ? 0xEDB88320U : 0U);
        }
    }

    return crc;
}

static uint32_t crc32_compute(
    const uint8_t *data,
    size_t length)
{
    return crc32_update(
        0xFFFFFFFFU, data, length
    ) ^ 0xFFFFFFFFU;
}

/* Receive an exact 5-byte ACK/NACK response. */
static esp_err_t wait_for_ack(uint32_t sequence)
{
    uint8_t response[OTA_PROTOCOL_ACK_SIZE] = {0};
    size_t received_total = 0;

    int64_t deadline =
        esp_timer_get_time() +
        (int64_t)OTA_ACK_TIMEOUT_MS * 1000;

    while (received_total < sizeof(response))
    {
        int64_t remaining_us =
            deadline - esp_timer_get_time();

        if (remaining_us <= 0)
        {
            ESP_LOGW(TAG, "ACK timeout");
            return ESP_ERR_TIMEOUT;
        }

        uint32_t remaining_ms =
            (uint32_t)((remaining_us + 999) / 1000);

        int received = uart_app_receive(
            response + received_total,
            sizeof(response) - received_total,
            remaining_ms
        );

        if (received < 0)
        {
            ESP_LOGE(TAG, "UART receive failed");
            return ESP_FAIL;
        }

        ESP_LOGI(TAG, "UART received %d bytes", received);

        if (received > 0)
        {
            received_total += (size_t)received;
            stats.uart_bytes_received += (uint64_t)received;

            ESP_LOG_BUFFER_HEX(
                "ACK_RAW",
                response,
                received_total
            );
        }
    }

    uint8_t response_type = response[0];
    uint32_t response_sequence = read_u32(&response[1]);

    ESP_LOGI(
        TAG,
        "ACK type=0x%02X, sequence=%lu",
        response_type,
        (unsigned long)response_sequence
    );

    if (response_sequence != sequence)
    {
        ESP_LOGW(
            TAG,
            "Expected seq=%lu, received seq=%lu",
            (unsigned long)sequence,
            (unsigned long)response_sequence
        );
        return ESP_FAIL;
    }

    if (response_type == UART_PACKET_ACK)
        return ESP_OK;

    if (response_type == UART_PACKET_NACK)
    {
        ESP_LOGW(TAG, "STM32 rejected packet");
        return ESP_FAIL;
    }

    ESP_LOGW(
        TAG,
        "Unexpected ACK type: 0x%02X",
        response_type
    );

    return ESP_FAIL;
}

/* Send packet with retries and wait for ACK. */
static esp_err_t send_packet(
    uart_packet_type_t type,
    uint32_t sequence,
    const uint8_t *payload,
    size_t length)
{
    if (length > OTA_CHUNK_SIZE)
        return ESP_ERR_INVALID_SIZE;

    if (length > 0 && payload == NULL)
        return ESP_ERR_INVALID_ARG;

    uint8_t packet[
        OTA_HEADER_SIZE +
        OTA_CHUNK_SIZE +
        OTA_CRC_SIZE
    ];

    write_u16(&packet[0], OTA_PROTOCOL_MAGIC);
    packet[2] = OTA_PROTOCOL_VERSION;
    packet[3] = (uint8_t)type;

    write_u32(&packet[4], sequence);
    write_u32(&packet[8], (uint32_t)length);

    if (length > 0)
    {
        memcpy(
            &packet[OTA_HEADER_SIZE],
            payload,
            length
        );
    }

    uint32_t packet_crc = crc32_compute(
        packet,
        OTA_HEADER_SIZE + length
    );

    write_u32(
        &packet[OTA_HEADER_SIZE + length],
        packet_crc
    );

    size_t packet_length =
        OTA_HEADER_SIZE + length + OTA_CRC_SIZE;

		for (uint32_t attempt = 0;
		     attempt <= OTA_MAX_RETRIES;
		     attempt++)
		{
		    if (attempt > 0)
		        stats.retries++;

		    esp_err_t err = uart_app_flush_rx();

		    if (err != ESP_OK)
		        return err;

		    err = uart_app_send(
		        packet,
		        packet_length
		    );
        if (err == ESP_OK)
        {
            stats.uart_bytes_sent +=
                (uint64_t)packet_length;

            err = uart_app_wait_tx_done(
                OTA_ACK_TIMEOUT_MS
            );
        }

        if (err == ESP_OK)
            err = wait_for_ack(sequence);

        if (err == ESP_OK)
        {
            stats.packets_sent++;
            return ESP_OK;
        }

        ESP_LOGW(
            TAG,
            "Packet %lu attempt %lu failed",
            (unsigned long)sequence,
            (unsigned long)(attempt + 1)
        );
    }

    return ESP_FAIL;
}

/* Initialize OTA transfer module. */
esp_err_t ota_transfer_init(void)
{
    memset(&stats, 0, sizeof(stats));

    state = OTA_STATE_IDLE;
    next_sequence = 0;
    running_crc = 0xFFFFFFFFU;
    pending_length = 0U;

    return ESP_OK;
}

/* Begin firmware transfer. */
esp_err_t ota_transfer_start(size_t firmware_size)
{
    if (!uart_app_is_initialized())
        return ESP_ERR_INVALID_STATE;

    if (state == OTA_STATE_COMPLETED ||
        state == OTA_STATE_FAILED)
    {
        state = OTA_STATE_IDLE;
    }

    if (state == OTA_STATE_STARTED ||
        state == OTA_STATE_TRANSFERRING)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (firmware_size == 0 ||
        firmware_size > OTA_MAX_FIRMWARE_SIZE)
    {
        return ESP_ERR_INVALID_SIZE;
    }

    esp_err_t err = uart_app_flush_rx();

    if (err != ESP_OK)
        return err;

    memset(&stats, 0, sizeof(stats));

    stats.firmware_size = firmware_size;
    stats.start_time_us = esp_timer_get_time();

    next_sequence = 0;
    running_crc = 0xFFFFFFFFU;
    pending_length = 0U;
    state = OTA_STATE_STARTED;

    /* Version 1 manifest: method, version, flags, transfer/output sizes, CRCs. */
    if (configured_output_size == 0U) return ESP_ERR_INVALID_STATE;
    uint8_t payload[20] = {0};
    payload[0] = configured_method;
    payload[1] = 1U;
    write_u32(payload+4, (uint32_t)firmware_size);
    write_u32(payload+8, configured_output_size);
    write_u32(payload+12, configured_output_crc);
    write_u32(payload+16, configured_base_crc);

    err = send_packet(
        UART_PACKET_START,
        next_sequence,
        payload,
        sizeof(payload)
    );

    if (err != ESP_OK)
    {
        state = OTA_STATE_FAILED;
        stats.end_time_us = esp_timer_get_time();
        return err;
    }

    next_sequence++;

    ESP_LOGI(
        TAG,
        "OTA started: %u bytes",
        (unsigned int)firmware_size
    );

    return ESP_OK;
}

/*
 * Send one buffered DATA packet.
 * Only the final firmware packet may be unaligned.
 */
static esp_err_t send_pending_chunk(void)
{
    if (pending_length == 0U)
        return ESP_OK;

    esp_err_t err = send_packet(
        UART_PACKET_DATA,
        next_sequence,
        pending_chunk,
        pending_length
    );

    if (err != ESP_OK)
        return err;

    next_sequence++;
    pending_length = 0U;

    return ESP_OK;
}

/*
 * Accept arbitrary HTTP fragment sizes.
 * Send full 1024-byte UART packets.
 */
esp_err_t ota_transfer_data(
    const uint8_t *data,
    size_t length)
{
    if (state != OTA_STATE_STARTED &&
        state != OTA_STATE_TRANSFERRING)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (data == NULL || length == 0U)
        return ESP_ERR_INVALID_ARG;

    if (stats.bytes_transferred > stats.firmware_size ||
        length > stats.firmware_size -
                 stats.bytes_transferred)
    {
        return ESP_ERR_INVALID_SIZE;
    }

    size_t offset = 0U;

    while (offset < length)
    {
        size_t space =
            OTA_CHUNK_SIZE - pending_length;

        size_t take = length - offset;

        if (take > space)
            take = space;

        memcpy(
            pending_chunk + pending_length,
            data + offset,
            take
        );

        running_crc = crc32_update(
            running_crc,
            data + offset,
            take
        );

        pending_length += take;
        stats.bytes_transferred += take;
        offset += take;

        if (pending_length == OTA_CHUNK_SIZE)
        {
            esp_err_t err = send_pending_chunk();

            if (err != ESP_OK)
            {
                state = OTA_STATE_FAILED;
                stats.end_time_us =
                    esp_timer_get_time();
                return err;
            }
        }
    }

    state = OTA_STATE_TRANSFERRING;
    return ESP_OK;
}

/* Receive STM32 installation benchmark report. */
static esp_err_t receive_stm32_report(void)
{
    uint8_t report[45] = {0};
    size_t received = 0;

    const int64_t deadline =
        esp_timer_get_time() + 120000000LL;

    while (received < sizeof(report))
    {
        int64_t remaining_us =
            deadline - esp_timer_get_time();

        if (remaining_us <= 0)
        {
            ESP_LOGE(
                TAG,
                "STM32 installation report timeout"
            );
            return ESP_ERR_TIMEOUT;
        }

        uint32_t timeout_ms =
            (uint32_t)((remaining_us + 999LL) / 1000LL);

        int n = uart_app_receive(
            report + received,
            sizeof(report) - received,
            timeout_ms
        );

        if (n < 0)
        {
            ESP_LOGE(
                TAG,
                "STM32 report UART read failed"
            );
            return ESP_FAIL;
        }

        if (n > 0)
        {
            received += (size_t)n;

            ESP_LOGI(
                TAG,
                "STM32 report: received %d bytes",
                n
            );

            stats.uart_bytes_received +=
                (uint64_t)n;
        }
    }

    if (report[0] != 0x16U)
    {
        ESP_LOGE(
            TAG,
            "Invalid STM32 report type: 0x%02X",
            report[0]
        );
        return ESP_FAIL;
    }

	const uint32_t reported_crc = read_u32(&report[29]);
	const uint32_t reported_status = read_u32(&report[1]);

	ESP_LOGI(TAG,
	         "STM32 status=%lu, reported CRC=0x%08lX, expected CRC=0x%08lX",
	         (unsigned long)reported_status,
	         (unsigned long)reported_crc,
	         (unsigned long)configured_output_crc);

	if (reported_status != 0U)
	{
	    ESP_LOGE(TAG, "STM32 installation failed: status=%lu",
	             (unsigned long)reported_status);
	    return ESP_FAIL;
	}

	if (reported_crc != configured_output_crc)
	{
	    ESP_LOGE(TAG, "STM32 firmware CRC mismatch");
	    return ESP_FAIL;
	}

    if (reported_crc != configured_output_crc)
    {
        ESP_LOGE(
            TAG,
            "STM32 installation report CRC mismatch"
        );
        return ESP_FAIL;
    }

    stats.stm32_final_status =
        read_u32(&report[1]);

    stats.stm32_update_ms =
        read_u32(&report[5]);

    stats.stm32_install_ms =
        read_u32(&report[9]);

    stats.stm32_flash_erase_ms =
        read_u32(&report[13]);

    stats.stm32_flash_write_ms =
        read_u32(&report[17]);

    stats.stm32_flash_program_bytes =
        read_u32(&report[21]);

    stats.stm32_flash_sectors_requested =
        read_u32(&report[25]);

    stats.stm32_static_ram_bytes =
        read_u32(&report[33]);

    stats.stm32_peak_heap_bytes =
        read_u32(&report[37]);

    stats.stm32_peak_stack_bytes =
        read_u32(&report[41]);

    ESP_LOGI(
        TAG,
        "STM32 RAM: static=%lu, heap=%lu, stack=%lu bytes",
        (unsigned long)stats.stm32_static_ram_bytes,
        (unsigned long)stats.stm32_peak_heap_bytes,
        (unsigned long)stats.stm32_peak_stack_bytes
    );

    stats.stm32_report_received = true;

    ESP_LOGI(
        TAG,
        "STM32 installation status=%lu, update=%lu ms, install=%lu ms",
        (unsigned long)stats.stm32_final_status,
        (unsigned long)stats.stm32_update_ms,
        (unsigned long)stats.stm32_install_ms
    );

    return stats.stm32_final_status == 0U
        ? ESP_OK
        : ESP_FAIL;
}

/* Complete firmware transfer. */
esp_err_t ota_transfer_finish(void)
{
    if (state != OTA_STATE_STARTED &&
        state != OTA_STATE_TRANSFERRING)
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (stats.bytes_transferred !=
        stats.firmware_size)
    {
        state = OTA_STATE_FAILED;
        stats.end_time_us = esp_timer_get_time();
        return ESP_ERR_INVALID_SIZE;
    }

    /* Send the final partial DATA packet. */
    esp_err_t err = send_pending_chunk();

    if (err != ESP_OK)
    {
        state = OTA_STATE_FAILED;
        stats.end_time_us = esp_timer_get_time();
        return err;
    }

    stats.firmware_crc32 =
        running_crc ^ 0xFFFFFFFFU;

    uint8_t payload[4];

    write_u32(
        payload,
        stats.firmware_crc32
    );

    err = send_packet(
        UART_PACKET_END,
        next_sequence,
        payload,
        sizeof(payload)
    );

    stats.end_time_us = esp_timer_get_time();

    if (err != ESP_OK)
    {
        state = OTA_STATE_FAILED;
        return err;
    }

    /* END ACK confirms reception, not installation. */
    err = receive_stm32_report();

    stats.end_time_us = esp_timer_get_time();

    if (err != ESP_OK)
    {
        state = OTA_STATE_FAILED;
        return err;
    }

    state = OTA_STATE_COMPLETED;

    ESP_LOGI(
        TAG,
        "OTA completed: %u bytes, CRC32: 0x%08lx",
        (unsigned int)stats.bytes_transferred,
        (unsigned long)stats.firmware_crc32
    );

    ESP_LOGI(
        TAG,
        "Transfer time: %llu us",
        (unsigned long long)(
            stats.end_time_us -
            stats.start_time_us
        )
    );

    uint64_t elapsed_us =
        stats.end_time_us - stats.start_time_us;

    ESP_LOGI(
        TAG,
        "UART TX bytes (including retries): %llu",
        (unsigned long long)stats.uart_bytes_sent
    );

    ESP_LOGI(
        TAG,
        "UART RX bytes (ACK/NACK): %llu",
        (unsigned long long)stats.uart_bytes_received
    );

    ESP_LOGI(
        TAG,
        "Packets acknowledged: %lu",
        (unsigned long)stats.packets_sent
    );

    ESP_LOGI(
        TAG,
        "Packet retries: %lu",
        (unsigned long)stats.retries
    );

    if (elapsed_us > 0)
    {
        ESP_LOGI(
            TAG,
            "Firmware throughput: %llu bytes/s",
            (unsigned long long)(
                (uint64_t)stats.bytes_transferred *
                1000000ULL / elapsed_us
            )
        );
    }

    return ESP_OK;
}

/* Abort firmware transfer. */
void ota_transfer_abort(void)
{
    if (state == OTA_STATE_STARTED ||
        state == OTA_STATE_TRANSFERRING ||
        state == OTA_STATE_FAILED)
    {
        state = OTA_STATE_FAILED;
        stats.end_time_us = esp_timer_get_time();

        ESP_LOGW(TAG, "OTA transfer aborted");
    }
}

/* Get current transfer state. */
ota_transfer_state_t ota_transfer_get_state(void)
{
    return state;
}

/* Get transfer statistics. */
ota_transfer_stats_t ota_transfer_get_stats(void)
{
    return stats;
}

/* Probe shares the existing framed UART sender, CRC32 and ACK handling.
   Must not run concurrently with firmware upload. */
esp_err_t ota_transfer_probe(const uint8_t *data, size_t length,
                             uint64_t *elapsed_us, uint32_t *retries)
{
    if (!data || length != OTA_CHUNK_SIZE || !elapsed_us || !retries)
        return ESP_ERR_INVALID_ARG;
    if (!uart_app_is_initialized() || state == OTA_STATE_STARTED ||
        state == OTA_STATE_TRANSFERRING)
        return ESP_ERR_INVALID_STATE;

    ota_transfer_stats_t saved = stats;
    uint32_t previous_retries = stats.retries;
    int64_t start = esp_timer_get_time();
    esp_err_t err = send_packet((uart_packet_type_t)0x07U,
                                0U, data, length);
    *elapsed_us = (uint64_t)(esp_timer_get_time() - start);
    *retries = stats.retries - previous_retries;
    stats = saved; /* Probe does not alter OTA benchmark totals. */
    return err;
}
