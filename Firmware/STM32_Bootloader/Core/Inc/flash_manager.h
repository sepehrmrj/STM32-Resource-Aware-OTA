#ifndef FLASH_MANAGER_H_
#define FLASH_MANAGER_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "stm32f4xx_hal.h"
#include "boot_config.h"

typedef enum {
    FLASH_MGR_OK = 0,
    FLASH_MGR_ERROR,
    FLASH_MGR_INVALID_ADDRESS,
    FLASH_MGR_INVALID_SIZE,
    FLASH_MGR_ALIGNMENT_ERROR,
    FLASH_MGR_ERASE_ERROR,
    FLASH_MGR_WRITE_ERROR,
    FLASH_MGR_VERIFY_ERROR
} FlashManager_Status_t;

void FlashManager_Init(void);

bool FlashManager_IsValidRange(
    uint32_t address,
    uint32_t size
);

FlashManager_Status_t FlashManager_EraseApplication(void);

FlashManager_Status_t FlashManager_EraseDeltaOutput(uint32_t output_size);

FlashManager_Status_t FlashManager_EraseStaging(
    uint32_t firmware_size
);

FlashManager_Status_t FlashManager_Write(
    uint32_t address,
    const uint8_t *data,
    uint32_t size
);

FlashManager_Status_t FlashManager_Read(
    uint32_t address,
    uint8_t *buffer,
    uint32_t size
);

FlashManager_Status_t FlashManager_Verify(
    uint32_t address,
    const uint8_t *data,
    uint32_t size
);

#ifdef __cplusplus
}
#endif

#endif
