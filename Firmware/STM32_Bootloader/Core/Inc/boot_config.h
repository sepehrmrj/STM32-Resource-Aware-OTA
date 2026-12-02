
#ifndef BOOT_CONFIG_H_
#define BOOT_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/*
 * STM32F429ZITx OTA Bootloader Configuration
 *
 * PC -> Wi-Fi -> ESP32 -> UART -> STM32
 *
 * IMPORTANT:
 * Verify the MCU's actual Flash bank configuration
 * before enabling Flash erase operations.
 *
 * This design is not yet power-failure-safe.
 */

/* ==========================================
 * 1. INTERNAL FLASH
 * ========================================== */

#define FLASH_BASE_ADDR          0x08000000UL
#define FLASH_TOTAL_SIZE         (2UL * 1024UL * 1024UL)
#define FLASH_END_ADDR           0x08200000UL

/*
 * Bootloader:
 * 0x08000000 - 0x0801FFFF (128 KB)
 *
 * Application:
 * 0x08020000 - 0x080FFFFF (896 KB)
 *
 * OTA staging:
 * 0x08100000 - 0x081FFFFF (1 MB)
 */
#define OTA_DELTA_PATCH_MAX_SIZE (128UL * 1024UL)
#define OTA_DELTA_OUTPUT_ADDR    0x08120000UL
#define OTA_DELTA_OUTPUT_SIZE    (896UL * 1024UL)
#define BOOTLOADER_START_ADDR    0x08000000UL
#define BOOTLOADER_SIZE          (128UL * 1024UL)
#define BOOTLOADER_END_ADDR      0x08020000UL

#define APP_START_ADDR           0x08020000UL
#define APP_MAX_SIZE             (896UL * 1024UL)
#define APP_END_ADDR             0x08100000UL

#define OTA_STAGING_START_ADDR   0x08100000UL
#define OTA_STAGING_SIZE         (1024UL * 1024UL)
#define OTA_STAGING_END_ADDR     0x08200000UL

/* ==========================================
 * 2. FIRMWARE
 * ========================================== */

#define FIRMWARE_MAX_SIZE        APP_MAX_SIZE

#define FIRMWARE_HEADER_MAGIC    0x4F544131UL
#define FIRMWARE_HEADER_VERSION  1UL
#define FIRMWARE_ALIGNMENT       4UL

/* ==========================================
 * 3. UART COMMUNICATION
 * ========================================== */

#define OTA_UART_BAUDRATE       19200UL
#define OTA_UART_TIMEOUT_MS      1000UL
#define OTA_HANDSHAKE_TIMEOUT_MS 3000UL

#define OTA_PACKET_MAX_PAYLOAD   1024UL
#define OTA_MAX_RETRIES          5UL

/* ==========================================
 * 4. OTA METHODS
 * ========================================== */

/*
 * Only FULL OTA is implemented.
 * Other algorithms will be enabled after
 * their decoding/patch engines are added.
 */

#define OTA_ENABLE_FULL          1
#define OTA_ENABLE_COMPRESSED   1
#define OTA_ENABLE_BSDIFF        1
#define OTA_ENABLE_XDELTA        1

#define OTA_VERIFY_CRC           1

/*
 * CRC32 detects accidental corruption.
 * It does not authenticate firmware.
 */
#define OTA_REQUIRE_SIGNATURE    0

/* ==========================================
 * 5. BOOTLOADER BEHAVIOR
 * ========================================== */

#define BOOT_UPDATE_WAIT_MS      3000UL
#define BOOT_MAX_FAILED_ATTEMPTS 3UL
#define BOOT_AUTO_JUMP_TO_APP    1

#define BOOT_LED_PORT            GPIOG
#define BOOT_LED_PIN             GPIO_PIN_13

#define OTA_LED_PORT             GPIOG
#define OTA_LED_PIN              GPIO_PIN_14

/* ==========================================
 * 6. MEMORY BUFFERS
 * ========================================== */

#define OTA_RX_BUFFER_SIZE       1040UL
#define OTA_FLASH_BUFFER_SIZE    1024UL
#define OTA_PATCH_BUFFER_SIZE    4096UL

/* ==========================================
 * 7. BENCHMARK SETTINGS
 * ========================================== */

#define OTA_BENCHMARK_ENABLE     1

#define OTA_MEASURE_TRANSFER     1
#define OTA_MEASURE_FLASH_TIME   1
#define OTA_MEASURE_VERIFY_TIME  1
#define OTA_MEASURE_PATCH_TIME   0

/* ==========================================
 * 8. COMPILE-TIME VALIDATION
 * ========================================== */

#if (BOOTLOADER_END_ADDR != APP_START_ADDR)
#error "Bootloader/application boundaries mismatch"
#endif

#if (APP_END_ADDR > OTA_STAGING_START_ADDR)
#error "Application overlaps OTA staging"
#endif

#if (OTA_STAGING_END_ADDR > FLASH_END_ADDR)
#error "OTA staging exceeds internal Flash"
#endif

#if (FIRMWARE_MAX_SIZE > OTA_STAGING_SIZE)
#error "Firmware cannot fit in OTA staging"
#endif

#if (OTA_PACKET_MAX_PAYLOAD > 1024UL)
#error "OTA packet payload exceeds protocol limit"
#endif

#ifdef __cplusplus
}
#endif

#endif /* BOOT_CONFIG_H_ */
