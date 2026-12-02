
#ifndef BOOTLOADER_H_
#define BOOTLOADER_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#include "ota_protocol.h"

/*
 * STM32F429 OTA BOOTLOADER
 *
 * MCU: STM32F429ZITx
 * UART: USART1
 * Wi-Fi bridge: ESP32
 *
 * Supported OTA methods:
 * FULL       - Implemented
 * COMPRESSED - Planned
 * BSDIFF     - Planned
 * XDELTA     - Planned
 */

/* ==========================================
 * Bootloader States
 * ========================================== */

typedef enum
{
    BOOT_STATE_INIT = 0,
    BOOT_STATE_CHECK_UPDATE,
    BOOT_STATE_RECEIVING,
    BOOT_STATE_VERIFYING,
    BOOT_STATE_INSTALLING,
    BOOT_STATE_JUMP_TO_APP,
    BOOT_STATE_ERROR
} Bootloader_State_t;

/* ==========================================
 * Bootloader Status Codes
 * ========================================== */

typedef enum
{
    BOOT_OK = 0,
    BOOT_ERROR,
    BOOT_ERROR_TIMEOUT,
    BOOT_ERROR_UART,
    BOOT_ERROR_CRC,
    BOOT_ERROR_FLASH,
    BOOT_ERROR_INVALID_APP,
    BOOT_ERROR_INVALID_SIZE,
    BOOT_ERROR_UNSUPPORTED_FORMAT
} Bootloader_Status_t;

/* ==========================================
 * OTA Update Types
 * ========================================== */

/* Preserve compatibility with existing code.
 * OTA method IDs are defined in ota_protocol.h.
 */
typedef OTA_Method_t OTA_UpdateType_t;

#define OTA_TYPE_FULL        OTA_METHOD_FULL
#define OTA_TYPE_COMPRESSED  OTA_METHOD_COMPRESSED
#define OTA_TYPE_BSDIFF      OTA_METHOD_BSDIFF
#define OTA_TYPE_XDELTA      OTA_METHOD_XDELTA

/* ==========================================
 * Bootloader Context
 * ========================================== */

typedef struct
{
    Bootloader_State_t state;
    Bootloader_Status_t last_error;

    OTA_UpdateType_t update_type;

    /* Final firmware information */
    uint32_t firmware_size;
    uint32_t firmware_crc;

    /* Transferred OTA artifact */
    uint32_t transfer_size;
    uint32_t bytes_received;

    /* Delta-update base image */
    uint32_t base_crc;

    /* Timing */
    uint32_t update_start_time;

    bool update_requested;

} Bootloader_Context_t;

/* ==========================================
 * Initialization and Main Loop
 * ========================================== */

void Bootloader_Init(void);

void Bootloader_Run(void);

void Bootloader_ResetContext(void);

/* ==========================================
 * OTA Processing
 * ========================================== */

bool Bootloader_CheckUpdate(void);

Bootloader_Status_t Bootloader_ProcessUpdate(void);

Bootloader_Status_t Bootloader_VerifyFirmware(void);

Bootloader_Status_t Bootloader_InstallFirmware(void);

/* ==========================================
 * Method Dispatching
 * ========================================== */

/* Determine whether an OTA method is implemented */
bool Bootloader_IsMethodSupported(
    OTA_UpdateType_t method
);

/* Install firmware using selected method */
Bootloader_Status_t Bootloader_DispatchUpdate(void);

/* ==========================================
 * Application Management
 * ========================================== */

bool Bootloader_IsApplicationValid(void);

void Bootloader_JumpToApplication(void);

/* ==========================================
 * Bootloader Status
 * ========================================== */

Bootloader_State_t Bootloader_GetState(void);

Bootloader_Status_t Bootloader_GetLastError(void);

void Bootloader_SetError(
    Bootloader_Status_t error
);

#ifdef __cplusplus
}
#endif

#endif /* BOOTLOADER_H_ */
