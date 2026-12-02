
#ifndef OTA_BENCHMARK_H_
#define OTA_BENCHMARK_H_

#include <stdint.h>

/*
 * Observe ota_bench in STM32CubeIDE Live Expressions
 * or at the breakpoint immediately before
 * BootJump_ToApplication().
 *
 * Times are HAL ticks (milliseconds).
 *
 * Cycle counts are DWT CPU cycles spent inside
 * instrumented calls; 32-bit intervals must
 * be less than 2^32 cycles.
 *
 * No UART logging: the UART remains dedicated
 * to the OTA protocol.
 */
void OTA_Benchmark_MonitorStack(void);
typedef struct
{
    uint32_t uart_rx_bytes;
    uint32_t uart_ack_bytes;
    uint32_t ack_packets;
    uint32_t accepted_firmware_bytes;
    uint32_t accepted_data_packets;

    uint32_t duplicate_packets;
    uint32_t nack_packets;

    uint32_t flash_erase_calls;
    uint32_t flash_sectors_requested;

    uint32_t flash_program_words;
    uint32_t flash_program_bytes;

    uint32_t flash_erase_ms;
    uint32_t flash_write_ms;

    uint32_t flash_erase_cycles;
    uint32_t flash_write_cycles;
    uint32_t flash_write_calls;


    uint32_t staging_verify_ms;
    uint32_t install_ms;
    uint32_t update_ms;

    uint32_t update_started_tick;
    uint32_t transfer_completed_tick;
    uint32_t update_finished_tick;

    uint32_t firmware_size;
    uint32_t firmware_crc32;

    uint32_t final_status;

    uint32_t static_ram_bytes;
    uint32_t peak_stack_bytes;
    uint32_t peak_heap_bytes;
    /* final_status: 1 = installed, 2 = failed. */

} OTA_Benchmark_t;

extern volatile OTA_Benchmark_t ota_bench;

void OTA_Benchmark_Reset(void);

void OTA_Benchmark_EnableCycleCounter(void);

#endif /* OTA_BENCHMARK_H_ */
