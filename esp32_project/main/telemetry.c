/*
 * telemetry.c
 *
 *  Created on: 25-Oct-2026
 *      Author: USER
 */




 
 #include "telemetry.h"

 #include <string.h>
 #include <inttypes.h>

 #include "esp_log.h"
 #include "esp_timer.h"
 #include "esp_heap_caps.h"

 static const char *TAG = "OTA_TELEMETRY";

 static telemetry_stats_t stats;
 static bool session_active = false;

 // --------------------------------------------
 // Initialize telemetry
 // --------------------------------------------

 esp_err_t telemetry_init(void)
 {
     memset(&stats, 0, sizeof(stats));
     session_active = false;

     return ESP_OK;
 }

 // --------------------------------------------
 // Method name
 // --------------------------------------------

 const char *telemetry_method_name(
     telemetry_method_t method)
 {
     switch (method)
     {
         case TELEMETRY_METHOD_FULL:
             return "Full OTA";

         case TELEMETRY_METHOD_COMPRESSED:
             return "Compressed OTA";

         case TELEMETRY_METHOD_BSDIFF:
             return "BSDiff";

         case TELEMETRY_METHOD_XDELTA:
             return "XDelta";

         default:
             return "Unknown";
     }
 }

 // --------------------------------------------
 // Start measurement
 // --------------------------------------------

 void telemetry_start(
     telemetry_method_t method,
     size_t firmware_size)
 {
     memset(&stats, 0, sizeof(stats));

     stats.method = method;
     stats.firmware_size = firmware_size;

     stats.start_time_us =
         (uint64_t)esp_timer_get_time();

     stats.heap_free_before =
         heap_caps_get_free_size(
             MALLOC_CAP_8BIT
         );

     stats.heap_min_free =
         heap_caps_get_minimum_free_size(
             MALLOC_CAP_8BIT
         );

     session_active = true;

     ESP_LOGI(
         TAG,
         "Measurement started: %s, size=%u",
         telemetry_method_name(method),
         (unsigned int)firmware_size
     );
 }

 // --------------------------------------------
 // Communication measurements
 // --------------------------------------------

 void telemetry_record_tx(size_t bytes)
 {
     if (session_active)
     {
         stats.uart_tx_bytes += bytes;
     }
 }

 void telemetry_record_rx(size_t bytes)
 {
     if (session_active)
     {
         stats.uart_rx_bytes += bytes;
     }
 }

 void telemetry_record_payload(size_t bytes)
 {
     if (session_active)
     {
         stats.payload_bytes += bytes;
     }
 }

 void telemetry_record_packet(void)
 {
     if (session_active)
     {
         stats.packets_sent++;
     }
 }

 void telemetry_record_retry(void)
 {
     if (session_active)
     {
         stats.retries++;
     }
 }

 // --------------------------------------------
 // CPU cycles
 // --------------------------------------------

 void telemetry_add_cpu_cycles(uint32_t cycles)
 {
     if (session_active)
     {
         stats.cpu_cycles += cycles;
     }
 }

 // --------------------------------------------
 // Finish measurement
 // --------------------------------------------

 void telemetry_finish(bool success)
 {
     if (!session_active)
     {
         return;
     }

     stats.end_time_us =
         (uint64_t)esp_timer_get_time();

     stats.elapsed_time_us =
         stats.end_time_us - stats.start_time_us;

     stats.heap_free_after =
         heap_caps_get_free_size(
             MALLOC_CAP_8BIT
         );

     size_t minimum_free =
         heap_caps_get_minimum_free_size(
             MALLOC_CAP_8BIT
         );

     if (minimum_free < stats.heap_min_free)
     {
         stats.heap_min_free = minimum_free;
     }

     if (stats.heap_free_before >
         stats.heap_min_free)
     {
         stats.heap_peak_usage_estimate =
             stats.heap_free_before -
             stats.heap_min_free;
     }
     else
     {
         stats.heap_peak_usage_estimate = 0;
     }

     stats.success = success;
     session_active = false;

     ESP_LOGI(
         TAG,
         "Measurement finished: %s",
         success ? "SUCCESS" : "FAILED"
     );
 }

 // --------------------------------------------
 // Get statistics
 // --------------------------------------------

 telemetry_stats_t telemetry_get_stats(void)
 {
     return stats;
 }

 // --------------------------------------------
 // Print measurement report
 // --------------------------------------------

 void telemetry_print_report(void)
 {
     ESP_LOGI(TAG, "========== OTA REPORT ==========");

     ESP_LOGI(
         TAG,
         "Method: %s",
         telemetry_method_name(stats.method)
     );

     ESP_LOGI(
         TAG,
         "Firmware size: %u bytes",
         (unsigned int)stats.firmware_size
     );

     ESP_LOGI(
         TAG,
         "Payload bytes: %u",
         (unsigned int)stats.payload_bytes
     );

     ESP_LOGI(
         TAG,
         "UART TX bytes: %u",
         (unsigned int)stats.uart_tx_bytes
     );

     ESP_LOGI(
         TAG,
         "UART RX bytes: %u",
         (unsigned int)stats.uart_rx_bytes
     );

     ESP_LOGI(
         TAG,
         "Packets sent: %" PRIu32,
         stats.packets_sent
     );

     ESP_LOGI(
         TAG,
         "Retries: %" PRIu32,
         stats.retries
     );

     ESP_LOGI(
         TAG,
         "Elapsed time: %" PRIu64 " us",
         stats.elapsed_time_us
     );

     ESP_LOGI(
         TAG,
         "Heap free before: %u bytes",
         (unsigned int)stats.heap_free_before
     );

     ESP_LOGI(
         TAG,
         "Heap free after: %u bytes",
         (unsigned int)stats.heap_free_after
     );

     ESP_LOGI(
         TAG,
         "Heap peak usage estimate: %u bytes",
         (unsigned int)stats.heap_peak_usage_estimate
     );

     ESP_LOGI(
         TAG,
         "Measured CPU cycles: %" PRIu64,
         stats.cpu_cycles
     );

     ESP_LOGI(
         TAG,
         "Result: %s",
         stats.success ? "SUCCESS" : "FAILED"
     );

     ESP_LOGI(TAG, "================================");
 }
