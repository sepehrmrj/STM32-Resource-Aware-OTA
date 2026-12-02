/*
 *  firmware_verify.c
 *
 *  Created on: Oct 27, 2026
 *      Author: USER
 */



#include "firmware_verify.h"

#include "flash_manager.h"
#include "ota_protocol.h"

#include <stddef.h>

/*
 * STM32F429 memory regions.
 *
 * Main SRAM:
 *   0x20000000 - 0x2002FFFF
 *
 * CCM RAM:
 *   0x10000000 - 0x1000FFFF
 */

#define FW_SRAM_START      0x20000000UL
#define FW_SRAM_END        0x20030000UL

#define FW_CCM_START       0x10000000UL
#define FW_CCM_END         0x10010000UL

#define FW_CRC_CHUNK_SIZE  256U


/* ==========================================================
 * PRIVATE HELPERS
 * ========================================================== */

static uint32_t FirmwareVerify_ReadWord(
    uint32_t address)
{
    return *(const volatile uint32_t *)
        (uintptr_t)address;
}


/*
 * Check initial MSP.
 *
 * The initial stack pointer may equal the
 * exclusive upper boundary of a RAM region
 * because the stack grows downward.
 */
static bool FirmwareVerify_IsValidStack(
    uint32_t stack_pointer)
{
    if ((stack_pointer & 0x7UL) != 0UL)
    {
        return false;
    }

    if ((stack_pointer > FW_SRAM_START) &&
        (stack_pointer <= FW_SRAM_END))
    {
        return true;
    }

    if ((stack_pointer > FW_CCM_START) &&
        (stack_pointer <= FW_CCM_END))
    {
        return true;
    }

    return false;
}


/*
 * Check the reset handler address.
 *
 * Cortex-M reset vectors must have
 * the Thumb-state bit set.
 */
static bool FirmwareVerify_IsValidResetHandler(
    uint32_t reset_handler,
    uint32_t execution_address)
{
    if ((reset_handler & 1UL) == 0UL)
    {
        return false;
    }

    uint32_t handler_address =
        reset_handler & ~1UL;

    if (execution_address != APP_START_ADDR)
    {
        return false;
    }

    return
        (handler_address >= APP_START_ADDR) &&
        (handler_address < APP_END_ADDR);
}


/* ==========================================================
 * FIRMWARE SIZE VALIDATION
 * ========================================================== */

bool FirmwareVerify_IsValidSize(uint32_t size)
{
    return (size >= 8UL) &&
           (size <= FIRMWARE_MAX_SIZE);
}


/* ==========================================================
 * VECTOR TABLE VALIDATION
 * ========================================================== */

FirmwareVerify_Status_t FirmwareVerify_CheckVectorTable(
    uint32_t image_address,
    uint32_t execution_address)
{
    if (!FlashManager_IsValidRange(
            image_address,
            8UL))
    {
        return FW_VERIFY_INVALID_ADDRESS;
    }

    if (execution_address != APP_START_ADDR)
    {
        return FW_VERIFY_INVALID_ADDRESS;
    }

    uint32_t initial_sp =
        FirmwareVerify_ReadWord(image_address);

    uint32_t reset_handler =
        FirmwareVerify_ReadWord(image_address + 4UL);

    if (!FirmwareVerify_IsValidStack(initial_sp))
    {
        return FW_VERIFY_INVALID_STACK;
    }

    if (!FirmwareVerify_IsValidResetHandler(
            reset_handler,
            execution_address))
    {
        return FW_VERIFY_INVALID_RESET_HANDLER;
    }

    return FW_VERIFY_OK;
}


/* ==========================================================
 * CRC32 CALCULATION
 * ========================================================== */

uint32_t FirmwareVerify_CalculateCRC(
    uint32_t address,
    uint32_t size)
{
    /*
     * This function returns zero on invalid
     * ranges. Use CheckCRC() to distinguish
     * errors from valid CRC values.
     */
    if (!FlashManager_IsValidRange(address, size))
    {
        return 0UL;
    }

    /*
     * Compute CRC-32/ISO-HDLC incrementally.
     *
     * The polynomial and reflection match
     * OTA_Protocol_CRC32().
     */
    uint32_t crc = 0xFFFFFFFFUL;

    const uint8_t *data =
        (const uint8_t *)(uintptr_t)address;

    for (uint32_t i = 0UL; i < size; i++)
    {
        crc ^= data[i];

        for (uint32_t bit = 0UL; bit < 8UL; bit++)
        {
            if ((crc & 1UL) != 0UL)
            {
                crc = (crc >> 1) ^ 0xEDB88320UL;
            }
            else
            {
                crc >>= 1;
            }
        }
    }

    return crc ^ 0xFFFFFFFFUL;
}


/* ==========================================================
 * CRC32 VERIFICATION
 * ========================================================== */

FirmwareVerify_Status_t FirmwareVerify_CheckCRC(
    uint32_t address,
    uint32_t size,
    uint32_t expected_crc)
{
    if (!FirmwareVerify_IsValidSize(size))
    {
        return FW_VERIFY_INVALID_SIZE;
    }

    if (!FlashManager_IsValidRange(address, size))
    {
        return FW_VERIFY_INVALID_ADDRESS;
    }

    uint32_t calculated_crc =
        FirmwareVerify_CalculateCRC(
            address,
            size
        );

    if (calculated_crc != expected_crc)
    {
        return FW_VERIFY_CRC_MISMATCH;
    }

    return FW_VERIFY_OK;
}


/* ==========================================================
 * COMPLETE IMAGE VERIFICATION
 * ========================================================== */

FirmwareVerify_Status_t FirmwareVerify_CheckImage(
    uint32_t image_address,
    uint32_t execution_address,
    uint32_t size,
    uint32_t expected_crc)
{
    /*
     * Step 1: Validate firmware size.
     */
    if (!FirmwareVerify_IsValidSize(size))
    {
        return FW_VERIFY_INVALID_SIZE;
    }

    /*
     * Step 2: Validate image address.
     */
    if (!FlashManager_IsValidRange(
            image_address,
            size))
    {
        return FW_VERIFY_INVALID_ADDRESS;
    }

    /*
     * Only application and staging regions
     * are accepted for firmware verification.
     */
    bool in_application =
        (image_address >= APP_START_ADDR) &&
        (image_address < APP_END_ADDR) &&
        (size <= APP_END_ADDR - image_address);

    bool in_staging =
        (image_address >= OTA_STAGING_START_ADDR) &&
        (image_address < OTA_STAGING_END_ADDR) &&
        (size <= OTA_STAGING_END_ADDR - image_address);

    if (!in_application && !in_staging)
    {
        return FW_VERIFY_INVALID_ADDRESS;
    }

    /*
     * Step 3: Validate vector table.
     */
    FirmwareVerify_Status_t status =
        FirmwareVerify_CheckVectorTable(
            image_address,
            execution_address
        );

    if (status != FW_VERIFY_OK)
    {
        return status;
    }

    /*
     * Step 4: Verify firmware CRC32.
     */
    return FirmwareVerify_CheckCRC(
        image_address,
        size,
        expected_crc
    );
}
