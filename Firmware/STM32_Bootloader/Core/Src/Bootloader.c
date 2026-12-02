/*
 * bootloader.c
 *
 * STM32F429 OTA Bootloader
 *
 * Full OTA:
 * 1. Receive firmware into staging Flash
 * 2. Verify firmware
 * 3. Erase application Flash
 * 4. Copy firmware into application Flash
 * 5. Verify installed firmware
 * 6. Jump to application
 */

#include "bootloader.h"
#include "boot_config.h"
#include "boot_jump.h"
#include "ota_receiver.h"
#include "flash_manager.h"
#include "firmware_verify.h"
#include "ota_benchmark.h"
#include "ota_lz4.h"
#include "ota_bsdiff.h"
#include "ota_xdelta.h"

#include "stm32f4xx_hal.h"
#include "usart.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

/* ==========================================
 * Configuration
 * ========================================== */

/*
 * Temporary safety limit.
 * Increase only after Flash and memory
 * configuration have been verified.
 */
#define BOOT_TEST_MAX_IMAGE_SIZE  (16UL * 1024UL)

#define BOOT_COPY_BUFFER_SIZE     256U

/* ==========================================
 * Private variables
 * ========================================== */
extern void OTA_Benchmark_FinalizeStack(void);
static Bootloader_Context_t boot_context;

static uint8_t copy_buffer[BOOT_COPY_BUFFER_SIZE];

/* ==========================================
 * Private helpers
 * ========================================== */

static void Bootloader_SetState(
    Bootloader_State_t state)
{
    boot_context.state = state;
}

static bool Bootloader_IsImageSizeValid(
    uint32_t size)
{
    return (size >= 8UL) &&
           (size <= BOOT_TEST_MAX_IMAGE_SIZE) &&
           (size <= FIRMWARE_MAX_SIZE);
}

static void Bootloader_SendBenchmarkReport(void)
{
	OTA_Benchmark_FinalizeStack();
	uint8_t report[45] = {0};

    report[0] = OTA_CMD_STATUS;

    const uint32_t values[11] =
    {
        ota_bench.final_status,
        ota_bench.update_ms,
        ota_bench.install_ms,
        ota_bench.flash_erase_ms,
        ota_bench.flash_write_ms,
        ota_bench.flash_program_bytes,
        ota_bench.flash_sectors_requested,
        ota_bench.firmware_crc32,
        ota_bench.static_ram_bytes,
        ota_bench.peak_heap_bytes,
        ota_bench.peak_stack_bytes
    };

    for (uint32_t i = 0U; i < 11U; i++)
    {
        uint32_t value = values[i];

        for (uint32_t j = 0U; j < 4U; j++)
        {
            report[1U + i * 4U + j] =
                (uint8_t)(value >> (8U * j));
        }
    }

    (void)HAL_UART_Transmit(
        &huart1,
        report,
        sizeof(report),
        1000U
    );
}

/* ==========================================
 * Initialization
 * ========================================== */

void Bootloader_Init(void)
{
    memset(
        &boot_context,
        0,
        sizeof(boot_context)
    );

    boot_context.state = BOOT_STATE_INIT;
    boot_context.last_error = BOOT_OK;
    boot_context.update_type = OTA_TYPE_FULL;
    boot_context.update_start_time = HAL_GetTick();

    HAL_GPIO_WritePin(
        GPIOG,
        GPIO_PIN_13,
        GPIO_PIN_RESET
    );

    HAL_GPIO_WritePin(
        GPIOG,
        GPIO_PIN_14,
        GPIO_PIN_RESET
    );

    Bootloader_SetState(BOOT_STATE_CHECK_UPDATE);
}

void Bootloader_ResetContext(void)
{
    Bootloader_Init();
}

/* ==========================================
 * Supported methods
 * ========================================== */

bool Bootloader_IsMethodSupported(
    OTA_UpdateType_t method)
{
    switch (method)
    {
        case OTA_TYPE_FULL:
            return true;

        case OTA_TYPE_COMPRESSED: return OTA_ENABLE_COMPRESSED != 0;
        case OTA_TYPE_BSDIFF:     return OTA_ENABLE_BSDIFF != 0;
        case OTA_TYPE_XDELTA:     return OTA_ENABLE_XDELTA != 0;
        default: return false;
    }
}

/* ==========================================
 * Check OTA request
 * ========================================== */

bool Bootloader_CheckUpdate(void)
{
    if (OTA_Receiver_IsUpdateActive() ||
        OTA_Receiver_IsTransferComplete())
    {
        boot_context.update_requested = true;
        return true;
    }

    return false;
}

/* ==========================================
 * Process OTA transfer
 * ========================================== */

Bootloader_Status_t Bootloader_ProcessUpdate(void)
{
    if (OTA_Receiver_IsTransferComplete())
    {
        return BOOT_OK;
    }

    if (OTA_Receiver_IsUpdateActive())
    {
        return BOOT_ERROR_TIMEOUT;
    }

    return BOOT_ERROR_UART;
}

/* ==========================================
 * Firmware verification
 * ========================================== */

Bootloader_Status_t Bootloader_VerifyFirmware(void)
{
    if (!OTA_Receiver_IsTransferComplete())
    {
        return BOOT_ERROR;
    }

    const OTA_Manifest_t *manifest =
        OTA_Receiver_GetManifest();

    if (manifest == NULL)
    {
        return BOOT_ERROR;
    }

    if (!Bootloader_IsMethodSupported(
            manifest->method))
    {
        return BOOT_ERROR_UNSUPPORTED_FORMAT;
    }

    if (!Bootloader_IsImageSizeValid(
            manifest->output_size))
    {
        return BOOT_ERROR_INVALID_SIZE;
    }

    if (OTA_Receiver_GetBytesReceived() != manifest->transfer_size)
        return BOOT_ERROR_INVALID_SIZE;

    /* END CRC verifies transferred artifact; manifest CRC verifies final image. */
    uint32_t artifact_crc = OTA_Receiver_GetFirmwareCRC();
    if (FirmwareVerify_CheckCRC(OTA_STAGING_START_ADDR,
                                manifest->transfer_size, artifact_crc) != FW_VERIFY_OK)
        return BOOT_ERROR_CRC;

    uint32_t expected_crc = (manifest->manifest_version == 0U)
        ? artifact_crc : manifest->output_crc32;

    if (manifest->method == OTA_METHOD_FULL) {
        if (manifest->transfer_size != manifest->output_size ||
            FirmwareVerify_CheckImage(OTA_STAGING_START_ADDR,
                                      APP_START_ADDR, manifest->output_size,
                                      expected_crc) != FW_VERIFY_OK)
            return BOOT_ERROR_INVALID_APP;
    } else if (manifest->method == OTA_METHOD_BSDIFF ||
               manifest->method == OTA_METHOD_XDELTA) {
        if (manifest->transfer_size > OTA_DELTA_PATCH_MAX_SIZE ||
            manifest->output_size > OTA_DELTA_OUTPUT_SIZE)
            return BOOT_ERROR_INVALID_SIZE;
        /* Base CRC must match the existing firmware. The PC supplies its
           exact byte length separately as the first four patch bytes? No:
           use full application region CRC as a stable base fingerprint. */
        if (FirmwareVerify_CalculateCRC(APP_START_ADDR, APP_MAX_SIZE) !=
            manifest->base_crc32)
            return BOOT_ERROR_CRC;
    }

    boot_context.update_type =
        (OTA_UpdateType_t)manifest->method;

    boot_context.firmware_size =
        manifest->output_size;

    boot_context.firmware_crc =
        expected_crc;

    boot_context.transfer_size =
        manifest->transfer_size;

    boot_context.bytes_received =
        OTA_Receiver_GetBytesReceived();

    boot_context.base_crc =
        manifest->base_crc32;

    ota_bench.firmware_crc32 = expected_crc;

    return BOOT_OK;
}

/* ==========================================
 * Full OTA installation
 * ========================================== */

/* Copy a verified complete image from staging or delta output into app. */
static Bootloader_Status_t Bootloader_CopyImage(uint32_t source)
{
    if (FirmwareVerify_CheckImage(source, APP_START_ADDR,
            boot_context.firmware_size, boot_context.firmware_crc) != FW_VERIFY_OK)
        return BOOT_ERROR_INVALID_APP;
    if (FlashManager_EraseApplication() != FLASH_MGR_OK)
        return BOOT_ERROR_FLASH;
    for (uint32_t off = 0; off < boot_context.firmware_size; off += BOOT_COPY_BUFFER_SIZE) {
        uint32_t n = boot_context.firmware_size - off;
        if (n > BOOT_COPY_BUFFER_SIZE) n = BOOT_COPY_BUFFER_SIZE;
        if (FlashManager_Read(source + off, copy_buffer, n) != FLASH_MGR_OK ||
            FlashManager_Write(APP_START_ADDR + off, copy_buffer, n) != FLASH_MGR_OK)
            return BOOT_ERROR_FLASH;
    }
    return BOOT_OK;
}

Bootloader_Status_t Bootloader_InstallFirmware(void)
{
    if (!Bootloader_IsImageSizeValid(boot_context.firmware_size))
        return BOOT_ERROR_INVALID_SIZE;
    uint32_t started = HAL_GetTick();
    Bootloader_Status_t result = BOOT_ERROR_UNSUPPORTED_FORMAT;
    if (boot_context.update_type == OTA_TYPE_FULL) {
        result = Bootloader_CopyImage(OTA_STAGING_START_ADDR);
    } else if (boot_context.update_type == OTA_TYPE_COMPRESSED) {
        if (FlashManager_EraseApplication() != FLASH_MGR_OK)
            return BOOT_ERROR_FLASH;
        result = (OTA_LZ4_DecodeToApplication(boot_context.transfer_size,
                      boot_context.firmware_size) == OTA_LZ4_OK)
            ? BOOT_OK : BOOT_ERROR_FLASH;
    } else if (boot_context.update_type == OTA_TYPE_BSDIFF ||
               boot_context.update_type == OTA_TYPE_XDELTA) {
        if (FlashManager_EraseDeltaOutput(boot_context.firmware_size) != FLASH_MGR_OK)
            return BOOT_ERROR_FLASH;
        bool ok = (boot_context.update_type == OTA_TYPE_BSDIFF)
            ? (OTA_BSDIFF_Apply(boot_context.transfer_size, OTA_DELTA_OUTPUT_ADDR,
                                boot_context.firmware_size) == OTA_BSDIFF_OK)
            : (OTA_XDELTA_Apply(boot_context.transfer_size, OTA_DELTA_OUTPUT_ADDR,
                                boot_context.firmware_size) == OTA_XDELTA_OK);
        if (!ok) return BOOT_ERROR_INVALID_APP;
        result = Bootloader_CopyImage(OTA_DELTA_OUTPUT_ADDR);
    }
    if (result != BOOT_OK) return result;
    if (FirmwareVerify_CheckImage(APP_START_ADDR, APP_START_ADDR,
          boot_context.firmware_size, boot_context.firmware_crc) != FW_VERIFY_OK)
        return BOOT_ERROR_CRC;
    ota_bench.install_ms = HAL_GetTick() - started;
    return BOOT_OK;
}

Bootloader_Status_t Bootloader_DispatchUpdate(void)
{
    return Bootloader_InstallFirmware();
}

/* ==========================================
 * Application management
 * ========================================== */

bool Bootloader_IsApplicationValid(void)
{
    return BootJump_IsValidApplication();
}

void Bootloader_JumpToApplication(void)
{
    if (Bootloader_IsApplicationValid())
    {
        BootJump_ToApplication();
    }

    Bootloader_SetError(
        BOOT_ERROR_INVALID_APP
    );
}

/* ==========================================
 * Error handling
 * ========================================== */

void Bootloader_SetError(
    Bootloader_Status_t error)
{
    boot_context.last_error = error;

    ota_bench.final_status = (uint32_t)error;

    Bootloader_SetState(BOOT_STATE_ERROR);
}

Bootloader_State_t Bootloader_GetState(void)
{
    return boot_context.state;
}

Bootloader_Status_t Bootloader_GetLastError(void)
{
    return boot_context.last_error;
}

/* ==========================================
 * Main bootloader state machine
 * ========================================== */

void Bootloader_Run(void)
{
    switch (boot_context.state)
    {
        /* ----------------------------------
         * INIT
         * ---------------------------------- */

        case BOOT_STATE_INIT:
        {
            Bootloader_SetState(
                BOOT_STATE_CHECK_UPDATE
            );

            break;
        }

        /* ----------------------------------
         * CHECK FOR UPDATE
         * ---------------------------------- */

        case BOOT_STATE_CHECK_UPDATE:
        {
            if (Bootloader_CheckUpdate())
            {
                boot_context.update_start_time =
                    HAL_GetTick();

                Bootloader_SetState(
                    BOOT_STATE_RECEIVING
                );

                break;
            }

            uint32_t elapsed =
                HAL_GetTick() -
                boot_context.update_start_time;

            if (elapsed >= BOOT_UPDATE_WAIT_MS)
            {
            	if (false &&
            	    Bootloader_IsApplicationValid())
                {
                    Bootloader_SetState(
                        BOOT_STATE_JUMP_TO_APP
                    );
                }
                else
                {
                    /*
                     * No valid application:
                     * remain in bootloader and
                     * continue accepting updates.
                     */

                    boot_context.update_start_time =
                        HAL_GetTick();
                }
            }

            break;
        }

        /* ----------------------------------
         * RECEIVING
         * ---------------------------------- */

        case BOOT_STATE_RECEIVING:
        {
            if (OTA_Receiver_IsTransferComplete())
            {
                ota_bench.update_ms =
                    HAL_GetTick() -
                    boot_context.update_start_time;

                Bootloader_SetState(
                    BOOT_STATE_VERIFYING
                );

                break;
            }

            if (!OTA_Receiver_IsUpdateActive())
            {
                Bootloader_SetError(
                    BOOT_ERROR_UART
                );
            }

            break;
        }

        /* ----------------------------------
         * VERIFYING
         * ---------------------------------- */

        case BOOT_STATE_VERIFYING:
        {
            Bootloader_Status_t status =
                Bootloader_VerifyFirmware();

            if (status == BOOT_OK)
            {
                Bootloader_SetState(
                    BOOT_STATE_INSTALLING
                );
            }
            else
            {
            	 Bootloader_SetError(status);
            	    Bootloader_SendBenchmarkReport();
            }

            break;
        }

        /* ----------------------------------
         * INSTALLING
         * ---------------------------------- */

        case BOOT_STATE_INSTALLING:
        {
            Bootloader_Status_t status =
                Bootloader_DispatchUpdate();

            if (status == BOOT_OK)
            {
                ota_bench.final_status = BOOT_OK;

                HAL_GPIO_WritePin(
                    GPIOG,
                    GPIO_PIN_13,
                    GPIO_PIN_SET
                );

                Bootloader_SendBenchmarkReport();

                Bootloader_SetState(
                    BOOT_STATE_JUMP_TO_APP
                );
            }
            else
            {
                Bootloader_SetError(status);
                Bootloader_SendBenchmarkReport();
            }

            break;
        }

        /* ----------------------------------
         * JUMP TO APPLICATION
         * ---------------------------------- */

        case BOOT_STATE_JUMP_TO_APP:
        {
            if (Bootloader_IsApplicationValid())
            {
                Bootloader_JumpToApplication();
            }
            else
            {
                Bootloader_SetError(
                    BOOT_ERROR_INVALID_APP
                );
            }

            break;
        }

        /* ----------------------------------
         * ERROR
         * ---------------------------------- */

        case BOOT_STATE_ERROR:
        {
            HAL_GPIO_TogglePin(
                GPIOG,
                GPIO_PIN_14
            );

            HAL_Delay(200U);

            /*
             * If the existing application is
             * still valid, it can be launched.
             *
             * Otherwise, reset the receiver
             * and wait for another OTA update.
             */

            if (false && Bootloader_IsApplicationValid());
            else
            {
                OTA_Receiver_Abort();

                boot_context.update_requested = false;

                boot_context.update_start_time =
                    HAL_GetTick();

                Bootloader_SetState(
                    BOOT_STATE_CHECK_UPDATE
                );
            }

            break;
        }

        default:
        {
            Bootloader_SetError(BOOT_ERROR);
            break;
        }
    }
}
