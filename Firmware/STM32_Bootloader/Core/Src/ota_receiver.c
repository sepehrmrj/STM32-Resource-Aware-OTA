
#include "ota_receiver.h"
#include "ota_protocol.h"
#include "flash_manager.h"
#include "ota_benchmark.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

static OTA_ReceiverContext_t ctx;
static uint8_t rx_byte;

static volatile bool raw_pending = false;
static volatile bool decoded_pending = false;
static volatile bool uart_recovery_pending = false;

static uint32_t running_crc = 0xFFFFFFFFU;
static uint32_t verified_firmware_crc = 0U;

static uint32_t last_acked_sequence = 0U;
static uint8_t last_acked_command = 0U;
static bool have_last_ack = false;
static uint32_t last_progress_tick = 0U;

static uint32_t read32(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static uint32_t crc32_update(uint32_t crc,
                             const uint8_t *data,
                             uint32_t length)
{
    for (uint32_t i = 0; i < length; i++) {
        crc ^= data[i];
        for (uint32_t j = 0; j < 8; j++)
            crc = (crc >> 1) ^
                  ((crc & 1U) ? 0xEDB88320U : 0U);
    }
    return crc;
}

static uint32_t crc32_staging(uint32_t size)
{
    uint32_t crc = 0xFFFFFFFFU;
    const uint8_t *flash =
        (const uint8_t *)(uintptr_t)OTA_STAGING_START_ADDR;

    for (uint32_t i = 0; i < size; i++)
        crc = crc32_update(crc, &flash[i], 1U);

    return crc ^ 0xFFFFFFFFU;
}

static void clear_assembly(void)
{
    ctx.rx_length = 0U;
    ctx.expected_length = 0U;

    if (ctx.transfer_complete)
        ctx.state = OTA_RX_STATE_COMPLETE;
    else if (ctx.update_active)
        ctx.state = OTA_RX_STATE_RECEIVING_FIRMWARE;
    else
        ctx.state = OTA_RX_STATE_WAIT_HEADER;
}

static void set_error(OTA_ProtocolStatus_t error)
{
    ctx.last_error = error;
    ctx.state = OTA_RX_STATE_ERROR;
    if (ctx.retry_count < 255U)
        ctx.retry_count++;
}

static void send_ack(uint8_t command, uint32_t sequence)
{
    uint8_t buffer[OTA_PROTOCOL_ACK_SIZE];

    if (ctx.huart == NULL)
        return;

    if (OTA_Protocol_EncodeAck(command, sequence, buffer)
        != OTA_PROTO_OK)
        return;
    HAL_StatusTypeDef tx_status = HAL_UART_Transmit(
        ctx.huart,
        buffer,
        sizeof(buffer),
        1000U
    );

    if (tx_status != HAL_OK)
    {
        Error_Handler();
    }
    if (command == OTA_CMD_ACK)
        ota_bench.ack_packets++;
    else if (command == OTA_CMD_NACK)
        ota_bench.nack_packets++;
}

static void acknowledge(uint8_t command, uint32_t sequence)
{
    last_acked_command = command;
    last_acked_sequence = sequence;
    have_last_ack = true;
    ctx.last_error = OTA_PROTO_OK;
    ctx.retry_count = 0U;
    last_progress_tick = HAL_GetTick();
    send_ack(OTA_CMD_ACK, sequence);
}

volatile uint32_t probe_debug_error = 0;

static void reject(uint32_t sequence,
                   OTA_ProtocolStatus_t error)
{
    probe_debug_error = (uint32_t)error;
    set_error(error);
    send_ack(OTA_CMD_NACK, sequence);
}
void OTA_Receiver_Init(UART_HandleTypeDef *huart)
{
    memset(&ctx, 0, sizeof(ctx));
    ctx.huart = huart;
    ctx.state = OTA_RX_STATE_IDLE;
    ctx.last_error = OTA_PROTO_OK;
    ctx.manifest.method = OTA_METHOD_FULL;

    OTA_Protocol_Init();

    raw_pending = false;
    decoded_pending = false;
    uart_recovery_pending = false;
    running_crc = 0xFFFFFFFFU;
    verified_firmware_crc = 0U;
    have_last_ack = false;
    last_progress_tick = HAL_GetTick();
}

void OTA_Receiver_Reset(void)
{
    UART_HandleTypeDef *huart = ctx.huart;
    if (huart != NULL)
        (void)HAL_UART_AbortReceive(huart);
    OTA_Receiver_Init(huart);
}

HAL_StatusTypeDef OTA_Receiver_Start(void)
{
    if (ctx.huart == NULL)
        return HAL_ERROR;

    if (raw_pending || decoded_pending)
        return HAL_BUSY;

    clear_assembly();
    ctx.last_rx_time = HAL_GetTick();

    return HAL_UART_Receive_IT(ctx.huart, &rx_byte, 1U);
}

void OTA_Receiver_ProcessByte(uint8_t byte)
{
    ota_bench.uart_rx_bytes++;

    if (raw_pending || decoded_pending)
        return;

    ctx.last_rx_time = HAL_GetTick();

    if (ctx.rx_length == 0U) {
        if (byte == OTA_PROTOCOL_MAGIC_0)
            ctx.rx_buffer[ctx.rx_length++] = byte;
        return;
    }

    if (ctx.rx_length == 1U) {
        if (byte == OTA_PROTOCOL_MAGIC_1) {
            ctx.rx_buffer[ctx.rx_length++] = byte;
        } else {
            ctx.rx_length = 0U;
            if (byte == OTA_PROTOCOL_MAGIC_0)
                ctx.rx_buffer[ctx.rx_length++] = byte;
        }
        return;
    }

    if (ctx.rx_length >= OTA_RX_MAX_FRAME_SIZE) {
        set_error(OTA_PROTO_INVALID_LENGTH);
        clear_assembly();
        return;
    }

    ctx.rx_buffer[ctx.rx_length++] = byte;

    if (ctx.rx_length == OTA_PROTOCOL_HEADER_SIZE) {
        uint32_t payload_length = read32(ctx.rx_buffer + 8U);

        if (payload_length > OTA_PROTOCOL_MAX_PAYLOAD) {
            set_error(OTA_PROTO_INVALID_LENGTH);
            clear_assembly();
            return;
        }

        ctx.expected_length = (uint16_t)(
            OTA_PROTOCOL_HEADER_SIZE +
            payload_length +
            OTA_PROTOCOL_CRC_SIZE
        );
        ctx.state = OTA_RX_STATE_WAIT_PAYLOAD;
    }

    if (ctx.expected_length != 0U &&
        ctx.rx_length == ctx.expected_length) {
        raw_pending = true;
        ctx.state = OTA_RX_STATE_FRAME_READY;
    }
}

void OTA_Receiver_RxCallback(UART_HandleTypeDef *huart)
{
    if (huart == NULL || huart != ctx.huart)
        return;

    OTA_Receiver_ProcessByte(rx_byte);

    if (!raw_pending && !decoded_pending) {
        if (HAL_UART_Receive_IT(huart, &rx_byte, 1U)
            != HAL_OK) {
            uart_recovery_pending = true;
        }
    }
}

void OTA_Receiver_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart != NULL && huart == ctx.huart) {
        uart_recovery_pending = true;
    }
}

void OTA_Receiver_Process(void)
{
    if (uart_recovery_pending) {
        uart_recovery_pending = false;

        if (ctx.huart != NULL)
            (void)HAL_UART_AbortReceive(ctx.huart);

        raw_pending = false;
        decoded_pending = false;
        clear_assembly();
        (void)OTA_Receiver_Start();
        return;
    }

    if (ctx.update_active &&
        (uint32_t)(HAL_GetTick() - last_progress_tick)
            > OTA_TRANSFER_IDLE_TIMEOUT_MS) {
        OTA_Receiver_Abort();
        return;
    }

    if (raw_pending) {
        uint32_t sequence = 0U;

        if (ctx.rx_length >= OTA_PROTOCOL_HEADER_SIZE)
            sequence = read32(ctx.rx_buffer + 4U);

        OTA_ProtocolStatus_t result =
            OTA_Protocol_Decode(ctx.rx_buffer,
                                ctx.rx_length,
                                &ctx.frame);

        raw_pending = false;

        if (result == OTA_PROTO_OK) {
            ctx.frame_ready = true;
            decoded_pending = true;
            ctx.state = OTA_RX_STATE_FRAME_READY;
            ctx.last_error = OTA_PROTO_OK;
        } else {
            reject(sequence, result);
            clear_assembly();

            if (ctx.huart != NULL) {
                (void)HAL_UART_AbortReceive(ctx.huart);
                (void)OTA_Receiver_Start();
            }
        }
        return;
    }

    if (!decoded_pending &&
        ctx.rx_length != 0U &&
        (uint32_t)(HAL_GetTick() - ctx.last_rx_time)
            > OTA_RX_FRAME_TIMEOUT_MS) {
        set_error(OTA_PROTO_TIMEOUT);

        if (ctx.huart != NULL)
            (void)HAL_UART_AbortReceive(ctx.huart);

        clear_assembly();
        (void)OTA_Receiver_Start();
    }
}

bool OTA_Receiver_IsFrameReady(void)
{
    return decoded_pending;
}

bool OTA_Receiver_GetFrame(OTA_Frame_t *frame)
{
    if (frame == NULL || !decoded_pending)
        return false;

    memcpy(frame, &ctx.frame, sizeof(*frame));

    ctx.frame_ready = false;
    decoded_pending = false;

    /*
     * Do not restart reception here.
     * Process the packet first.
     */
    return true;
}

void OTA_Receiver_TestHandleFrame(const OTA_Frame_t *frame)
{
    if (frame == NULL)
        return;

    uint32_t sequence = frame->header.sequence;
    uint32_t length = frame->header.payload_length;
    uint8_t command = frame->header.command;

    if (length > OTA_PROTOCOL_MAX_PAYLOAD) {
        reject(sequence, OTA_PROTO_INVALID_LENGTH);
        goto done;
    }

    if (have_last_ack &&
        sequence == last_acked_sequence &&
        command == last_acked_command) {
        send_ack(OTA_CMD_ACK, sequence);
        goto done;
    }

    /* Read-only probe: frame CRC is already checked by Decode.
       Never start an OTA session or write Flash. */
    if (command == OTA_CMD_PROBE) {
        if (ctx.update_active || ctx.transfer_complete) {
            reject(sequence, OTA_PROTO_BUSY);
        } else if (length != OTA_PROTOCOL_MAX_PAYLOAD) {
            reject(sequence, OTA_PROTO_INVALID_LENGTH);
        } else {
            acknowledge(command, sequence);
        }
        goto done;
    }

    if (command == OTA_CMD_HELLO) {
        acknowledge(command, sequence);
        goto done;
    }

    if (command == OTA_CMD_START_UPDATE) {
        if (sequence != 0U) {
            reject(sequence, OTA_PROTO_SEQUENCE_ERROR);
            goto done;
        }

        if (ctx.update_active || ctx.transfer_complete) {
            reject(sequence, OTA_PROTO_BUSY);
            goto done;
        }

        OTA_Manifest_t manifest;
        OTA_ProtocolStatus_t result =
            OTA_Protocol_ParseManifest(frame->payload,
                                       length, &manifest);

        if (result != OTA_PROTO_OK) {
            reject(sequence, result);
            goto done;
        }

        if (manifest.transfer_size == 0U ||
            manifest.transfer_size > OTA_STAGING_SIZE ||
            manifest.output_size < 8U ||
            manifest.output_size > FIRMWARE_MAX_SIZE) {
            reject(sequence, OTA_PROTO_INVALID_LENGTH);
            goto done;
        }

        if (manifest.method == OTA_METHOD_FULL &&
            manifest.transfer_size != manifest.output_size) {
            reject(sequence, OTA_PROTO_INVALID_LENGTH);
            goto done;
        }
        if (manifest.method != OTA_METHOD_FULL &&
            manifest.manifest_version != OTA_MANIFEST_VERSION) {
            reject(sequence, OTA_PROTO_INVALID_VERSION);
            goto done;
        }
        if ((manifest.method == OTA_METHOD_BSDIFF ||
             manifest.method == OTA_METHOD_XDELTA) &&
            (manifest.transfer_size > OTA_DELTA_PATCH_MAX_SIZE ||
             manifest.output_size > OTA_DELTA_OUTPUT_SIZE)) {
            reject(sequence, OTA_PROTO_INVALID_LENGTH);
            goto done;
        }

        if (FlashManager_EraseStaging(
                manifest.transfer_size) != FLASH_MGR_OK)
        {
            reject(sequence, OTA_PROTO_FLASH_ERROR);
            goto done;
        }

        ctx.manifest = manifest;
        ctx.total_size = manifest.transfer_size;
        ctx.bytes_received = 0U;
        ctx.expected_sequence = 1U;
        ctx.update_active = true;
        ctx.transfer_complete = false;

        running_crc = 0xFFFFFFFFU;
        verified_firmware_crc = 0U;
        ota_bench.update_started_tick = HAL_GetTick();

        acknowledge(command, sequence);
        goto done;
    }

    if (command == OTA_CMD_DATA) {
        if (!ctx.update_active ||
            sequence != ctx.expected_sequence) {
            reject(sequence, OTA_PROTO_SEQUENCE_ERROR);
            goto done;
        }

        if (length == 0U ||
            ctx.bytes_received > ctx.total_size ||
            length > ctx.total_size - ctx.bytes_received) {
            reject(sequence, OTA_PROTO_INVALID_LENGTH);
            goto done;
        }

        uint32_t offset = ctx.bytes_received;

        if ((offset & 3U) != 0U ||
            ((length & 3U) != 0U &&
             offset + length != ctx.total_size)) {
            reject(sequence, OTA_PROTO_INVALID_LENGTH);
            goto done;
        }

        FlashManager_Status_t result =
            FlashManager_Write(
                OTA_STAGING_START_ADDR + offset,
                frame->payload, length);

        if (result != FLASH_MGR_OK) {
            reject(sequence, OTA_PROTO_FLASH_ERROR);
            goto done;
        }

        running_crc = crc32_update(
            running_crc, frame->payload, length);

        ctx.bytes_received += length;
        ctx.expected_sequence++;

        acknowledge(command, sequence);
        goto done;
    }

    if (command == OTA_CMD_END_UPDATE) {
        if (!ctx.update_active ||
            sequence != ctx.expected_sequence ||
            length != 4U ||
            ctx.bytes_received != ctx.total_size) {
            reject(sequence, OTA_PROTO_SEQUENCE_ERROR);
            goto done;
        }

        uint32_t expected_crc = read32(frame->payload);
        uint32_t calculated_crc =
            running_crc ^ 0xFFFFFFFFU;

        if (calculated_crc != expected_crc) {
            reject(sequence, OTA_PROTO_CRC_ERROR);
            goto done;
        }

        uint32_t stored_crc =
            crc32_staging(ctx.total_size);

        if (stored_crc != expected_crc) {
            reject(sequence, OTA_PROTO_CRC_ERROR);
            goto done;
        }

        if (ctx.manifest.manifest_version != 0U &&
            ctx.manifest.method == OTA_METHOD_FULL &&
            ctx.manifest.output_crc32 != stored_crc) {
            reject(sequence, OTA_PROTO_CRC_ERROR);
            goto done;
        }

        verified_firmware_crc = stored_crc;
        ctx.transfer_complete = true;
        ctx.update_active = false;
        ctx.expected_sequence++;
        ctx.state = OTA_RX_STATE_COMPLETE;

        acknowledge(command, sequence);
        goto done;
    }

    if (command == OTA_CMD_ABORT) {
        OTA_Receiver_Abort();
        send_ack(OTA_CMD_ACK, sequence);
        return;
    }

    if (command == OTA_CMD_GET_STATUS) {
        acknowledge(command, sequence);
        goto done;
    }

    reject(sequence, OTA_PROTO_INVALID_COMMAND);

done:
    /*
     * Resume reception after command handling.
     * Sender must wait for ACK/NACK before
     * transmitting another frame.
     */
    if (ctx.huart != NULL) {
        (void)HAL_UART_AbortReceive(ctx.huart);
        (void)OTA_Receiver_Start();
    }
}

bool OTA_Receiver_IsUpdateActive(void)
{
    return ctx.update_active;
}

bool OTA_Receiver_IsTransferComplete(void)
{
    return ctx.transfer_complete;
}

uint32_t OTA_Receiver_GetBytesReceived(void)
{
    return ctx.bytes_received;
}

uint32_t OTA_Receiver_GetTotalSize(void)
{
    return ctx.total_size;
}

uint32_t OTA_Receiver_GetFirmwareCRC(void)
{
    return verified_firmware_crc;
}

OTA_ReceiverState_t OTA_Receiver_GetState(void)
{
    return ctx.state;
}

OTA_ProtocolStatus_t OTA_Receiver_GetLastError(void)
{
    return ctx.last_error;
}

const OTA_ReceiverContext_t *OTA_Receiver_GetContext(void)
{
    return &ctx;
}

OTA_Method_t OTA_Receiver_GetMethod(void)
{
    return ctx.manifest.method;
}

const OTA_Manifest_t *OTA_Receiver_GetManifest(void)
{
    return &ctx.manifest;
}

uint32_t OTA_Receiver_GetOutputSize(void)
{
    return ctx.manifest.output_size;
}

uint32_t OTA_Receiver_GetOutputCRC(void)
{
    return ctx.manifest.output_crc32;
}

uint32_t OTA_Receiver_GetBaseCRC(void)
{
    return ctx.manifest.base_crc32;
}

void OTA_Receiver_Abort(void)
{
    if (ctx.huart != NULL)
        (void)HAL_UART_AbortReceive(ctx.huart);

    ctx.update_active = false;
    ctx.transfer_complete = false;
    ctx.bytes_received = 0U;
    ctx.total_size = 0U;
    ctx.expected_sequence = 0U;
    ctx.frame_ready = false;

    memset(&ctx.manifest, 0, sizeof(ctx.manifest));
    ctx.manifest.method = OTA_METHOD_FULL;

    raw_pending = false;
    decoded_pending = false;
    have_last_ack = false;

    running_crc = 0xFFFFFFFFU;
    verified_firmware_crc = 0U;
    last_progress_tick = HAL_GetTick();

    clear_assembly();
    (void)OTA_Receiver_Start();
}

void OTA_Receiver_ClearError(void)
{
    ctx.last_error = OTA_PROTO_OK;
    ctx.retry_count = 0U;

    if (ctx.state == OTA_RX_STATE_ERROR)
        clear_assembly();
}
