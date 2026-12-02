#include "flash_manager.h"
#include "ota_benchmark.h"

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/*
 * STM32F429 Flash Manager
 *
 * IMPORTANT:
 * Flash erasing and programming are disabled by default.
 *
 * Verify the exact MCU part number and Flash sector layout
 * before changing FLASH_MGR_ENABLE_WRITE to 1.
 *
 * Current assumed layout:
 *
 * Bootloader: 0x08000000 - 0x0801FFFF
 * Application: 0x08020000 - 0x080FFFFF
 * Staging:     0x08100000 - 0x081FFFFF
 *
 * This implementation does not provide power-loss recovery.
 */

#ifndef FLASH_MGR_ENABLE_WRITE
#define FLASH_MGR_ENABLE_WRITE 1
#endif

/*
 * These sector identifiers assume a compatible
 * 2 MB, 24-sector STM32F429 Flash configuration.
 */
#define APP_FIRST_SECTOR      FLASH_SECTOR_5
#define APP_LAST_SECTOR       FLASH_SECTOR_11

#define STAGING_FIRST_SECTOR  FLASH_SECTOR_12
#define STAGING_LAST_SECTOR   FLASH_SECTOR_23

/* ------------------------------------------
 * Internal helpers
 * ------------------------------------------ */

static bool FlashManager_Inside(
    uint32_t address,
    uint32_t size,
    uint32_t start,
    uint32_t end)
{
    if (size == 0U)
        return false;

    if (address < start || address >= end)
        return false;

    return size <= (end - address);
}

static bool FlashManager_IsWritable(
    uint32_t address,
    uint32_t size)
{
    return FlashManager_Inside(
               address,
               size,
               APP_START_ADDR,
               APP_END_ADDR) ||
           FlashManager_Inside(
               address,
               size,
               OTA_STAGING_START_ADDR,
               OTA_STAGING_END_ADDR);
}

/* ------------------------------------------
 * Initialization
 * ------------------------------------------ */

void FlashManager_Init(void)
{
    /* No initialization required. */
}

/* ------------------------------------------
 * Address validation
 * ------------------------------------------ */

bool FlashManager_IsValidRange(
    uint32_t address,
    uint32_t size)
{
    return FlashManager_Inside(
        address,
        size,
        FLASH_BASE_ADDR,
        FLASH_END_ADDR);
}

/* ------------------------------------------
 * Sector erase
 * ------------------------------------------ */

static FlashManager_Status_t FlashManager_EraseSectors(
    uint32_t first_sector,
    uint32_t last_sector)
{
#if FLASH_MGR_ENABLE_WRITE == 0

    (void)first_sector;
    (void)last_sector;

    return FLASH_MGR_ERASE_ERROR;

#else

    if (last_sector < first_sector)
        return FLASH_MGR_INVALID_SIZE;

    FLASH_EraseInitTypeDef erase_config = {0};

    uint32_t sector_error = 0xFFFFFFFFUL;

    erase_config.TypeErase = FLASH_TYPEERASE_SECTORS;
    erase_config.VoltageRange = FLASH_VOLTAGE_RANGE_3;
    erase_config.Sector = first_sector;
    erase_config.NbSectors =
        last_sector - first_sector + 1U;

    OTA_Benchmark_MonitorStack();

    if (HAL_FLASH_Unlock() != HAL_OK)
        return FLASH_MGR_ERROR;

    __HAL_FLASH_CLEAR_FLAG(
        FLASH_FLAG_EOP |
        FLASH_FLAG_OPERR |
        FLASH_FLAG_WRPERR |
        FLASH_FLAG_PGAERR |
        FLASH_FLAG_PGPERR |
        FLASH_FLAG_PGSERR
    );

    uint32_t start_ms = HAL_GetTick();
    uint32_t start_cycles = DWT->CYCCNT;

    ota_bench.flash_erase_calls++;
    ota_bench.flash_sectors_requested +=
        erase_config.NbSectors;

    HAL_StatusTypeDef result = HAL_FLASHEx_Erase(
        &erase_config,
        &sector_error
    );

    ota_bench.flash_erase_cycles +=
        (uint32_t)(DWT->CYCCNT - start_cycles);

    ota_bench.flash_erase_ms +=
        (uint32_t)(HAL_GetTick() - start_ms);

    (void)HAL_FLASH_Lock();

    if (result != HAL_OK ||
        sector_error != 0xFFFFFFFFUL)
    {
        return FLASH_MGR_ERASE_ERROR;
    }

    return FLASH_MGR_OK;

#endif
}

/* ------------------------------------------
 * Erase application
 * ------------------------------------------ */

FlashManager_Status_t FlashManager_EraseApplication(void)
{
    return FlashManager_EraseSectors(
        APP_FIRST_SECTOR,
        APP_LAST_SECTOR
    );
}

/* ------------------------------------------
 * Erase staging
 * ------------------------------------------ */

FlashManager_Status_t FlashManager_EraseStaging(
    uint32_t firmware_size)
{
    if (firmware_size == 0U ||
        firmware_size > OTA_STAGING_SIZE)
    {
        return FLASH_MGR_INVALID_SIZE;
    }

    /*
     * STM32F429 Bank 2 sector sizes:
     * Sectors 12-15: 16 KB each
     * Sector 16:     64 KB
     * Sectors 17-23: 128 KB each
     */

    uint32_t remaining = firmware_size;
    uint32_t last_sector = STAGING_FIRST_SECTOR;

    for (uint32_t sector = STAGING_FIRST_SECTOR;
         sector <= STAGING_LAST_SECTOR;
         sector++)
    {
        uint32_t sector_size;

        if (sector <= FLASH_SECTOR_15)
        {
            sector_size = 16UL * 1024UL;
        }
        else if (sector == FLASH_SECTOR_16)
        {
            sector_size = 64UL * 1024UL;
        }
        else
        {
            sector_size = 128UL * 1024UL;
        }

        last_sector = sector;

        if (remaining <= sector_size)
        {
            return FlashManager_EraseSectors(
                STAGING_FIRST_SECTOR,
                last_sector
            );
        }

        remaining -= sector_size;
    }

    return FLASH_MGR_INVALID_SIZE;
}
/* Erase only sectors 17..23 for delta reconstruction. */
FlashManager_Status_t FlashManager_EraseDeltaOutput(uint32_t output_size)
{
    if (output_size < 8U || output_size > OTA_DELTA_OUTPUT_SIZE)
        return FLASH_MGR_INVALID_SIZE;
    uint32_t sectors = (output_size + 131071UL) / 131072UL;
    return FlashManager_EraseSectors(FLASH_SECTOR_17,
                                    FLASH_SECTOR_17 + sectors - 1U);
}

/* ------------------------------------------
 * Read Flash
 * ------------------------------------------ */

FlashManager_Status_t FlashManager_Read(
    uint32_t address,
    uint8_t *buffer,
    uint32_t size)
{
    if (buffer == NULL || size == 0U)
        return FLASH_MGR_INVALID_SIZE;

    if (!FlashManager_IsValidRange(address, size))
        return FLASH_MGR_INVALID_ADDRESS;

    memcpy(
        buffer,
        (const void *)(uintptr_t)address,
        size
    );

    return FLASH_MGR_OK;
}

/* ------------------------------------------
 * Verify Flash contents
 * ------------------------------------------ */

FlashManager_Status_t FlashManager_Verify(
    uint32_t address,
    const uint8_t *data,
    uint32_t size)
{
    if (data == NULL || size == 0U)
        return FLASH_MGR_INVALID_SIZE;

    if (!FlashManager_IsValidRange(address, size))
        return FLASH_MGR_INVALID_ADDRESS;

    if (memcmp(
            (const void *)(uintptr_t)address,
            data,
            size) != 0)
    {
        return FLASH_MGR_VERIFY_ERROR;
    }

    return FLASH_MGR_OK;
}

/* ------------------------------------------
 * Write Flash
 * ------------------------------------------ */

FlashManager_Status_t FlashManager_Write(
    uint32_t address,
    const uint8_t *data,
    uint32_t size)
{
    if (data == NULL || size == 0U)
        return FLASH_MGR_INVALID_SIZE;

    if (!FlashManager_IsWritable(address, size))
        return FLASH_MGR_INVALID_ADDRESS;

    /*
     * STM32F4 word programming requires
     * a 4-byte-aligned destination.
     */
    if ((address & 0x3U) != 0U)
        return FLASH_MGR_ALIGNMENT_ERROR;

#if FLASH_MGR_ENABLE_WRITE == 0

    return FLASH_MGR_WRITE_ERROR;

#else

    OTA_Benchmark_MonitorStack();

    if (HAL_FLASH_Unlock() != HAL_OK)
        return FLASH_MGR_ERROR;

    uint32_t start_ms = HAL_GetTick();
    uint32_t start_cycles = DWT->CYCCNT;

    FlashManager_Status_t status = FLASH_MGR_OK;

    for (uint32_t offset = 0U;
         offset < size;
         offset += 4U)
    {
        uint32_t word = 0xFFFFFFFFUL;

        uint32_t remaining = size - offset;
        uint32_t chunk =
            (remaining >= 4U) ? 4U : remaining;

        /*
         * Copy bytes into a 32-bit word.
         * Unused bytes remain 0xFF.
         */
        memcpy(&word, data + offset, chunk);

        if (HAL_FLASH_Program(
                FLASH_TYPEPROGRAM_WORD,
                address + offset,
                word) != HAL_OK)
        {
            status = FLASH_MGR_WRITE_ERROR;
            break;
        }

        ota_bench.flash_program_bytes += 4U;
    }

    ota_bench.flash_write_calls++;

    ota_bench.flash_write_cycles +=
        (uint32_t)(DWT->CYCCNT - start_cycles);

    ota_bench.flash_write_ms +=
        (uint32_t)(HAL_GetTick() - start_ms);

    (void)HAL_FLASH_Lock();

    if (status != FLASH_MGR_OK)
        return status;

    return FlashManager_Verify(
        address,
        data,
        size
    );

#endif
}
