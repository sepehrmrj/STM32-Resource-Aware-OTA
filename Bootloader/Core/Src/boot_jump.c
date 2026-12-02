/*
 * boot_jump.c
 *
 * STM32F429 OTA Bootloader
 * Application validation and execution.
 */

#include "boot_jump.h"
#include "boot_config.h"
#include "stm32f4xx_hal.h"

#include <stdint.h>
#include <stdbool.h>

/* STM32F429 memory regions */

#define SRAM_START_ADDR  0x20000000UL
#define SRAM_END_ADDR    0x20030000UL

#define CCM_START_ADDR   0x10000000UL
#define CCM_END_ADDR     0x10010000UL

#define THUMB_BIT        0x00000001UL

/* -----------------------------------------
 * Validate application stack pointer
 * ----------------------------------------- */

static bool BootJump_IsValidStack(uint32_t sp)
{
    bool valid_sram =
        (sp >= SRAM_START_ADDR) &&
        (sp <= SRAM_END_ADDR);

    bool valid_ccm =
        (sp >= CCM_START_ADDR) &&
        (sp <= CCM_END_ADDR);

    return ((sp & 0x7UL) == 0UL) &&
           (valid_sram || valid_ccm);
}

/* -----------------------------------------
 * Validate application vector table
 * ----------------------------------------- */

bool BootJump_IsValidApplication(void)
{
    uint32_t app_sp;
    uint32_t app_reset;
    uint32_t reset_address;

    app_sp = *(volatile uint32_t *)(APP_START_ADDR);

    app_reset =
        *(volatile uint32_t *)(APP_START_ADDR + 4UL);

    reset_address = app_reset & ~THUMB_BIT;

    if (!BootJump_IsValidStack(app_sp))
    {
        return false;
    }

    if ((app_reset & THUMB_BIT) == 0UL)
    {
        return false;
    }

    if ((reset_address < APP_START_ADDR) ||
        (reset_address >= APP_END_ADDR))
    {
        return false;
    }

    return true;
}

/* -----------------------------------------
 * Jump to application
 * ----------------------------------------- */

void BootJump_ToApplication(void)
{
    uint32_t app_sp;
    uint32_t app_reset;

    if (!BootJump_IsValidApplication())
    {
        return;
    }

    app_sp = *(volatile uint32_t *)(APP_START_ADDR);

    app_reset =
        *(volatile uint32_t *)(APP_START_ADDR + 4UL);

    /*
     * Stop bootloader peripheral activity.
     * Any active UART DMA must be stopped
     * before calling this function.
     */
    HAL_DeInit();

    /*
     * Disable interrupts during transition.
     */
    __disable_irq();

    /*
     * Stop SysTick.
     */
    SysTick->CTRL = 0UL;
    SysTick->LOAD = 0UL;
    SysTick->VAL  = 0UL;

    /*
     * Disable and clear NVIC interrupts.
     */
    for (uint32_t i = 0U; i < 8U; i++)
    {
        NVIC->ICER[i] = 0xFFFFFFFFUL;
        NVIC->ICPR[i] = 0xFFFFFFFFUL;
    }

    /*
     * Clear pending SysTick and PendSV.
     */
    SCB->ICSR =
        SCB_ICSR_PENDSTCLR_Msk |
        SCB_ICSR_PENDSVCLR_Msk;

    /*
     * Set application vector table.
     */
    SCB->VTOR = APP_START_ADDR;

    __DSB();
    __ISB();

    /*
     * Switch to privileged Thread mode
     * using the Main Stack Pointer.
     */
    __set_CONTROL(0UL);
    __ISB();

    /*
     * Set application MSP and branch
     * directly to its Reset_Handler.
     *
     * Re-enable interrupts immediately
     * before branching.
     */
    __asm volatile (
        "msr msp, %0 \n"
        "cpsie i     \n"
        "bx %1       \n"
        :
        : "r" (app_sp), "r" (app_reset)
        : "memory"
    );

    __builtin_unreachable();
}
