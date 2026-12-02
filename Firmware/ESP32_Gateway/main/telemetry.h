
#ifndef MAIN_TELEMETRY_H_
#define MAIN_TELEMETRY_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include "esp_err.h"

// OTA methods
typedef enum
{
    TELEMETRY_METHOD_FULL = 0,
    TELEMETRY_METHOD_COMPRESSED,
    TELEMETRY_METHOD_BSDIFF,
    TELEMETRY_METHOD_XDELTA
} telemetry_method_t;

// Measurement results
typedef struct
{
    telemetry_method_t method;

    // Firmware and communication
    size_t firmware_size;
    size_t payload_bytes;
    size_t uart_tx_bytes;
    size_t uart_rx_bytes;
    uint32_t packets_sent;
    uint32_t retries;

    // Timing
    uint64_t start_time_us;
    uint64_t end_time_us;
    uint64_t elapsed_time_us;

    // ESP32 heap measurements
    size_t heap_free_before;
    size_t heap_free_after;
    size_t heap_min_free;
    size_t heap_peak_usage_estimate;

    // CPU cycles measured in selected sections
    uint64_t cpu_cycles;

    // Outcome
    bool success;

} telemetry_stats_t;

// Initialize telemetry module
esp_err_t telemetry_init(void);

// Begin an OTA measurement session
void telemetry_start(
    telemetry_method_t method,
    size_t firmware_size
);

// Record communication
void telemetry_record_tx(size_t bytes);
void telemetry_record_rx(size_t bytes);
void telemetry_record_payload(size_t bytes);
void telemetry_record_packet(void);
void telemetry_record_retry(void);

// Record CPU cycles
void telemetry_add_cpu_cycles(uint32_t cycles);

// Finish measurement session
void telemetry_finish(bool success);

// Retrieve results
telemetry_stats_t telemetry_get_stats(void);

// Print results to ESP-IDF log
void telemetry_print_report(void);

// Convert method to readable name
const char *telemetry_method_name(
    telemetry_method_t method
);

#endif /* MAIN_TELEMETRY_H_ */
