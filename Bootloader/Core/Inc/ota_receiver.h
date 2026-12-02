
#ifndef  OTA_RECEIVER_H_
#define OTA_RECEIVER_H_

#include <stdint.h>
#include <stdbool.h>

#include "stm32f4xx_hal.h"
#include "ota_protocol.h"
#include "boot_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ==========================================
 * OTA Receiver Configuration
 * ========================================== */

#define OTA_RX_MAX_FRAME_SIZE \
    OTA_PROTOCOL_MAX_FRAME_SIZE

#define OTA_RX_FRAME_TIMEOUT_MS 1000UL

#define OTA_RX_MAX_RETRIES OTA_MAX_RETRIES

#define OTA_RX_INVALID_SEQUENCE 0xFFFFFFFFUL

#define OTA_TRANSFER_IDLE_TIMEOUT_MS 5000UL

/* ==========================================
 * Receiver States
 * ========================================== */

typedef enum
{
    OTA_RX_STATE_IDLE = 0,
    OTA_RX_STATE_WAIT_HEADER,
    OTA_RX_STATE_WAIT_PAYLOAD,
    OTA_RX_STATE_FRAME_READY,
    OTA_RX_STATE_RECEIVING_FIRMWARE,
    OTA_RX_STATE_COMPLETE,
    OTA_RX_STATE_ERROR
} OTA_ReceiverState_t;

/* ==========================================
 * Receiver Context
 * ========================================== */

typedef struct
{
    UART_HandleTypeDef *huart;

    OTA_ReceiverState_t state;
    OTA_ProtocolStatus_t last_error;

    /* UART frame assembly */
    uint8_t rx_buffer[OTA_RX_MAX_FRAME_SIZE];

    uint16_t rx_length;
    uint16_t expected_length;

    OTA_Frame_t frame;

    /* Extended OTA manifest */
    OTA_Manifest_t manifest;

    /* Transfer tracking */
    uint32_t expected_sequence;
    uint32_t bytes_received;
    uint32_t total_size;
    uint32_t last_rx_time;

    uint8_t retry_count;

    bool update_active;
    bool frame_ready;
    bool transfer_complete;

} OTA_ReceiverContext_t;

/* ==========================================
 * Initialization
 * ========================================== */

void OTA_Receiver_Init(
    UART_HandleTypeDef *huart
);

void OTA_Receiver_Reset(void);

HAL_StatusTypeDef OTA_Receiver_Start(void);

/* ==========================================
 * UART Reception
 * ========================================== */
void OTA_Receiver_ProcessByte(uint8_t byte);
void OTA_Receiver_RxCallback(UART_HandleTypeDef *huart);
void OTA_Receiver_ErrorCallback(UART_HandleTypeDef *huart);
void OTA_Receiver_Process(void);

bool OTA_Receiver_IsFrameReady(void);
bool OTA_Receiver_GetFrame(OTA_Frame_t *frame);
void OTA_Receiver_TestHandleFrame(const OTA_Frame_t *frame);

bool OTA_Receiver_IsUpdateActive(void);
bool OTA_Receiver_IsTransferComplete(void);

uint32_t OTA_Receiver_GetBytesReceived(void);
uint32_t OTA_Receiver_GetTotalSize(void);
uint32_t OTA_Receiver_GetFirmwareCRC(void);

OTA_ReceiverState_t OTA_Receiver_GetState(void);
OTA_ProtocolStatus_t OTA_Receiver_GetLastError(void);
const OTA_ReceiverContext_t *OTA_Receiver_GetContext(void);

OTA_Method_t OTA_Receiver_GetMethod(void);
const OTA_Manifest_t *OTA_Receiver_GetManifest(void);

uint32_t OTA_Receiver_GetOutputSize(void);
uint32_t OTA_Receiver_GetOutputCRC(void);
uint32_t OTA_Receiver_GetBaseCRC(void);

void OTA_Receiver_Abort(void);
void OTA_Receiver_ClearError(void);

#ifdef __cplusplus
}
#endif

#endif /* OTA_RECEIVER_H_ */
