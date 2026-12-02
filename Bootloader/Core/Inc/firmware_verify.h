

#ifndef FIRMWARE_VERIFY_H_
#define FIRMWARE_VERIFY_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#include "boot_config.h"

typedef enum
{
    FW_VERIFY_OK = 0,
    FW_VERIFY_ERROR,
    FW_VERIFY_INVALID_ADDRESS,
    FW_VERIFY_INVALID_SIZE,
    FW_VERIFY_INVALID_STACK,
    FW_VERIFY_INVALID_RESET_HANDLER,
    FW_VERIFY_CRC_MISMATCH

} FirmwareVerify_Status_t;


/*
 * Validate the size of a firmware image.
 */
bool FirmwareVerify_IsValidSize(uint32_t size);


/*
 * Check the initial stack pointer and
 * reset handler stored in the image.
 *
 * image_address:
 *   Where the firmware image is stored.
 *
 * execution_address:
 *   Where the image is linked to execute.
 *
 * This allows checking an application image
 * in staging Flash before installation.
 */
FirmwareVerify_Status_t FirmwareVerify_CheckVectorTable(
    uint32_t image_address,
    uint32_t execution_address
);


/*
 * Calculate firmware CRC32.
 *
 * Uses CRC-32/ISO-HDLC, the same algorithm
 * as the OTA protocol.
 */
uint32_t FirmwareVerify_CalculateCRC(
    uint32_t address,
    uint32_t size
);


/*
 * Compare calculated CRC32 against
 * the expected CRC32 from the manifest.
 */
FirmwareVerify_Status_t FirmwareVerify_CheckCRC(
    uint32_t address,
    uint32_t size,
    uint32_t expected_crc
);


/*
 * Verify a complete firmware image:
 *
 * 1. Validate size
 * 2. Validate address range
 * 3. Validate vector table
 * 4. Validate CRC32
 */
FirmwareVerify_Status_t FirmwareVerify_CheckImage(
    uint32_t image_address,
    uint32_t execution_address,
    uint32_t size,
    uint32_t expected_crc
);

#ifdef __cplusplus
}
#endif

#endif /* FIRMWARE_VERIFY_H_ */
