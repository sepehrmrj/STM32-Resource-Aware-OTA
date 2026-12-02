
/* USER CODE BEGIN Header */
/*
 * STM32F429 OTA Bootloader
 *
 * USART1:
 * PA9  = TX
 * PA10 = RX
 * 115200 baud, 8N1
 *
 * ESP32:
 * GPIO17 TX -> STM32 PA10 RX
 * GPIO16 RX <- STM32 PA9 TX
 * Common GND
 */
/* USER CODE END Header */

#include "main.h"
#include "crc.h"
#include "usart.h"
#include "gpio.h"

/* USER CODE BEGIN Includes */
#include "bootloader.h"
#include "boot_config.h"
#include "boot_jump.h"
#include "ota_protocol.h"
#include "ota_receiver.h"
#include "flash_manager.h"
#include "firmware_verify.h"
#include "ota_benchmark.h"

#include <stdint.h>
#include <string.h>
/* USER CODE END Includes */

/* USER CODE BEGIN PV */

extern uint8_t _sdata;
extern uint8_t _edata;
extern uint8_t _sbss;
extern uint8_t _ebss;
extern uint32_t _estack;
extern uint8_t _end;

static OTA_Frame_t received_frame;

volatile OTA_Benchmark_t ota_bench;

__attribute__((weak))
volatile uint32_t ota_peak_heap_bytes = 0U;

/* Stack watermark is initialized by Reset_Handler in startup assembly. */
#define STACK_PATTERN 0xA5A5A5A5UL

/* USER CODE END PV */

void SystemClock_Config(void);

/* USER CODE BEGIN 0 */

void OTA_Benchmark_Reset(void)
{
    uint32_t static_ram =
        ota_bench.static_ram_bytes;

    memset((void *)&ota_bench, 0,
           sizeof(ota_bench));

    ota_bench.static_ram_bytes = static_ram;
}

void OTA_Benchmark_EnableCycleCounter(void)
{
    CoreDebug->DEMCR |=
        CoreDebug_DEMCR_TRCENA_Msk;

    DWT->CTRL &= ~DWT_CTRL_CYCCNTENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

/*
 * Existing stack-pointer sampling.
 */
void OTA_Benchmark_MonitorStack(void)
{
    uint32_t sp = __get_MSP();

    uint32_t top =
        (uint32_t)(uintptr_t)&_estack;

    if (sp > top)
        return;

    uint32_t used = top - sp;

    if (used > ota_bench.peak_stack_bytes)
        ota_bench.peak_stack_bytes = used;
}

/*
 * Finalize the peak stack measurement.
 *
 * Call before sending the OTA benchmark report.
 */

void OTA_Benchmark_FinalizeStack(void)
{
    OTA_Benchmark_MonitorStack();

    uint32_t top =
        (uint32_t)(uintptr_t)&_estack;

    uint32_t bottom = top - 0x1000U; /* 4 KiB startup watermark */

    volatile const uint32_t *p =
        (volatile const uint32_t *)(uintptr_t)bottom;

    volatile const uint32_t *end =
        (volatile const uint32_t *)(uintptr_t)top;

    while (p < end && *p == STACK_PATTERN)
    {
        ++p;
    }

    volatile uint32_t watermark_untouched =
        (p == end);

    volatile uint32_t watermark_exhausted =
        (p == (volatile const uint32_t *)
              (uintptr_t)bottom);

    /* If the lowest word is overwritten, usage may exceed 4 KiB. */
    uint32_t peak = top - (uint32_t)(uintptr_t)p;

    if (peak > ota_bench.peak_stack_bytes)
    {
        ota_bench.peak_stack_bytes = peak;
    }

    ota_bench.peak_heap_bytes =
        ota_peak_heap_bytes;

    /* Breakpoint here */
    (void)watermark_untouched;
    (void)watermark_exhausted;
}

/*
 * USART1 receive-complete callback.
 */
void HAL_UART_RxCpltCallback(
    UART_HandleTypeDef *huart)
{
    if (huart != NULL &&
        huart->Instance == USART1)
    {
        OTA_Receiver_RxCallback(huart);
    }
}

/*
 * USART1 error callback.s
 */
void HAL_UART_ErrorCallback(
    UART_HandleTypeDef *huart)
{
    if (huart != NULL &&
        huart->Instance == USART1)
    {
        OTA_Receiver_ErrorCallback(huart);
    }
}

/* USER CODE END 0 */

int main(void)
{
    HAL_Init();

    SystemClock_Config();

    MX_GPIO_Init();
    MX_CRC_Init();
    MX_USART1_UART_Init();

    /* USER CODE BEGIN 2 */

    memset((void *)&ota_bench, 0,
           sizeof(ota_bench));

    ota_bench.static_ram_bytes =
        (uint32_t)(&_edata - &_sdata) +
        (uint32_t)(&_ebss - &_sbss);

    OTA_Benchmark_EnableCycleCounter();

    FlashManager_Init();

    OTA_Receiver_Init(&huart1);

    Bootloader_Init();

    if (OTA_Receiver_Start() != HAL_OK)
    {
        Error_Handler();
    }

    /* USER CODE END 2 */

    while (1)
    {
        /* USER CODE BEGIN WHILE */

        OTA_Receiver_Process();

        if (OTA_Receiver_GetFrame(&received_frame))
        {
            OTA_Receiver_TestHandleFrame(
                &received_frame
            );
        }

        ota_bench.peak_heap_bytes =
            ota_peak_heap_bytes;

        OTA_Benchmark_MonitorStack();

        Bootloader_Run();

        /* USER CODE END WHILE */
    }
}

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    __HAL_RCC_PWR_CLK_ENABLE();

    __HAL_PWR_VOLTAGESCALING_CONFIG(
        PWR_REGULATOR_VOLTAGE_SCALE3
    );

    RCC_OscInitStruct.OscillatorType =
        RCC_OSCILLATORTYPE_HSI;

    RCC_OscInitStruct.HSIState =
        RCC_HSI_ON;

    RCC_OscInitStruct.HSICalibrationValue =
        RCC_HSI_ON;

    RCC_OscInitStruct.PLL.PLLState =
        RCC_PLL_ON;

    RCC_OscInitStruct.PLL.PLLSource =
        RCC_PLLSOURCE_HSI;
    RCC_OscInitStruct.HSICalibrationValue =
        RCC_HSICALIBRATION_DEFAULT;

    RCC_OscInitStruct.PLL.PLLM = 8;
    RCC_OscInitStruct.PLL.PLLN = 84;
    RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
    RCC_OscInitStruct.PLL.PLLQ = 4;

    if (HAL_RCC_OscConfig(
            &RCC_OscInitStruct) != HAL_OK)
    {
        Error_Handler();
    }

    RCC_ClkInitStruct.ClockType =
        RCC_CLOCKTYPE_HCLK |
        RCC_CLOCKTYPE_SYSCLK |
        RCC_CLOCKTYPE_PCLK1 |
        RCC_CLOCKTYPE_PCLK2;

    RCC_ClkInitStruct.SYSCLKSource =
        RCC_SYSCLKSOURCE_PLLCLK;

    RCC_ClkInitStruct.AHBCLKDivider =
        RCC_SYSCLK_DIV1;

    RCC_ClkInitStruct.APB1CLKDivider =
        RCC_HCLK_DIV2;

    RCC_ClkInitStruct.APB2CLKDivider =
        RCC_HCLK_DIV1;

    if (HAL_RCC_ClockConfig(
            &RCC_ClkInitStruct,
            FLASH_LATENCY_2) != HAL_OK)
    {
        Error_Handler();
    }
}

void Error_Handler(void)
{
    __disable_irq();

    while (1)
    {
    }
}

#ifdef USE_FULL_ASSERT

void assert_failed(
    uint8_t *file,
    uint32_t line)
{
    (void)file;
    (void)line;
}

#endif
