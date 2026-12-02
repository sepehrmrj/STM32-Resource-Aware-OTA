
#include "ota_protocol.h"
#include <string.h>

/* Little-endian helpers */

static uint16_t read_u16(const uint8_t *p)
{
    return (uint16_t)p[0] |
           ((uint16_t)p[1] << 8);
}

static uint32_t read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void write_u32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

/* CRC32 IEEE 802.3 */

uint32_t OTA_Protocol_CRC32(
    const uint8_t *data,
    size_t length)
{
    if (data == NULL && length != 0U)
        return 0U;

    uint32_t crc = 0xFFFFFFFFU;

    for (size_t i = 0; i < length; i++)
    {
        crc ^= data[i];

        for (uint32_t bit = 0; bit < 8U; bit++)
        {
            crc = (crc >> 1) ^
                  ((crc & 1U) ? 0xEDB88320U : 0U);
        }
    }

    return crc ^ 0xFFFFFFFFU;
}

void OTA_Protocol_Init(void)
{
    /* Stateless protocol implementation. */
}

bool OTA_Protocol_IsValidCommand(uint8_t command)
{
    switch (command)
    {
        case OTA_CMD_HELLO:
        case OTA_CMD_START_UPDATE:
        case OTA_CMD_DATA:
        case OTA_CMD_END_UPDATE:
        case OTA_CMD_ABORT:
        case OTA_CMD_GET_STATUS:
        case OTA_CMD_ACK:
        case OTA_CMD_NACK:
        case OTA_CMD_STATUS:
        case OTA_CMD_PROBE:
            return true;

        default:
            return false;
    }
}

/* Encode UART frame */

OTA_ProtocolStatus_t OTA_Protocol_Encode(
    const OTA_Frame_t *frame,
    uint8_t *output,
    size_t capacity,
    size_t *output_length)
{
    if (!frame || !output || !output_length)
        return OTA_PROTO_ERROR;

    *output_length = 0U;

    uint32_t length = frame->header.payload_length;

    if (length > OTA_PROTOCOL_MAX_PAYLOAD)
        return OTA_PROTO_INVALID_LENGTH;

    if (!OTA_Protocol_IsValidCommand(
            frame->header.command))
        return OTA_PROTO_INVALID_COMMAND;

    size_t total = OTA_PROTOCOL_HEADER_SIZE +
                   (size_t)length +
                   OTA_PROTOCOL_CRC_SIZE;

    if (capacity < total)
        return OTA_PROTO_INVALID_LENGTH;

    output[0] = OTA_PROTOCOL_MAGIC_0;
    output[1] = OTA_PROTOCOL_MAGIC_1;
    output[2] = OTA_PROTOCOL_VERSION;
    output[3] = frame->header.command;

    write_u32(&output[4], frame->header.sequence);
    write_u32(&output[8], length);

    if (length != 0U)
    {
        memcpy(
            &output[OTA_PROTOCOL_HEADER_SIZE],
            frame->payload,
            length
        );
    }

    uint32_t crc = OTA_Protocol_CRC32(
        output,
        OTA_PROTOCOL_HEADER_SIZE + length
    );

    write_u32(
        &output[OTA_PROTOCOL_HEADER_SIZE + length],
        crc
    );

    *output_length = total;
    return OTA_PROTO_OK;
}

/* Decode UART frame */

OTA_ProtocolStatus_t OTA_Protocol_Decode(
    const uint8_t *input,
    size_t input_length,
    OTA_Frame_t *frame)
{
    if (!input || !frame)
        return OTA_PROTO_ERROR;

    if (input_length <
        OTA_PROTOCOL_HEADER_SIZE + OTA_PROTOCOL_CRC_SIZE)
        return OTA_PROTO_INVALID_LENGTH;

    if (read_u16(input) != OTA_PROTOCOL_MAGIC)
        return OTA_PROTO_INVALID_MAGIC;

    if (input[2] != OTA_PROTOCOL_VERSION)
        return OTA_PROTO_INVALID_VERSION;

    if (!OTA_Protocol_IsValidCommand(input[3]))
        return OTA_PROTO_INVALID_COMMAND;

    uint32_t length = read_u32(&input[8]);

    if (length > OTA_PROTOCOL_MAX_PAYLOAD)
        return OTA_PROTO_INVALID_LENGTH;

    size_t expected = OTA_PROTOCOL_HEADER_SIZE +
                      (size_t)length +
                      OTA_PROTOCOL_CRC_SIZE;

    if (input_length != expected)
        return OTA_PROTO_INVALID_LENGTH;

    uint32_t received_crc = read_u32(
        &input[OTA_PROTOCOL_HEADER_SIZE + length]
    );

    uint32_t computed_crc = OTA_Protocol_CRC32(
        input,
        OTA_PROTOCOL_HEADER_SIZE + length
    );

    if (received_crc != computed_crc)
        return OTA_PROTO_CRC_ERROR;

    memset(frame, 0, sizeof(*frame));

    frame->header.magic[0] = input[0];
    frame->header.magic[1] = input[1];
    frame->header.version = input[2];
    frame->header.command = input[3];
    frame->header.sequence = read_u32(&input[4]);
    frame->header.payload_length = length;

    if (length != 0U)
    {
        memcpy(
            frame->payload,
            &input[OTA_PROTOCOL_HEADER_SIZE],
            length
        );
    }

    frame->crc32 = received_crc;

    return OTA_PROTO_OK;
}

/* Parse OTA manifest */

OTA_ProtocolStatus_t OTA_Protocol_ParseManifest(
    const uint8_t *data,
    size_t length,
    OTA_Manifest_t *manifest)
{
    if (!data || !manifest)
        return OTA_PROTO_ERROR;

    memset(manifest, 0, sizeof(*manifest));

    /* Legacy FULL OTA: firmware size only */
    if (length == OTA_MANIFEST_LEGACY_SIZE)
    {
        manifest->method = OTA_METHOD_FULL;
        manifest->manifest_version = 0U;
        manifest->flags = OTA_MANIFEST_FLAG_NONE;
        manifest->transfer_size = read_u32(data);
        manifest->output_size = manifest->transfer_size;

        /* CRC is supplied by END packet. */
        return OTA_PROTO_OK;
    }

    if (length != OTA_MANIFEST_SIZE)
        return OTA_PROTO_INVALID_LENGTH;

    uint8_t method = data[0];
    uint8_t version = data[1];

    if (version != OTA_MANIFEST_VERSION)
        return OTA_PROTO_INVALID_VERSION;

    if (method > OTA_METHOD_XDELTA)
        return OTA_PROTO_UNSUPPORTED_METHOD;

    manifest->method = (OTA_Method_t)method;
    manifest->manifest_version = version;
    manifest->flags = read_u16(&data[2]);
    manifest->transfer_size = read_u32(&data[4]);
    manifest->output_size = read_u32(&data[8]);
    manifest->output_crc32 = read_u32(&data[12]);
    manifest->base_crc32 = read_u32(&data[16]);

    if (manifest->transfer_size == 0U ||
        manifest->output_size == 0U)
        return OTA_PROTO_INVALID_LENGTH;

    if (manifest->flags != OTA_MANIFEST_FLAG_NONE)
        return OTA_PROTO_INVALID_FIRMWARE;

    if (manifest->method == OTA_METHOD_FULL &&
        manifest->transfer_size != manifest->output_size)
        return OTA_PROTO_INVALID_LENGTH;

    return OTA_PROTO_OK;
}

/* Build standard framed ACK */

OTA_ProtocolStatus_t OTA_Protocol_BuildAck(
    OTA_Frame_t *frame,
    uint32_t sequence,
    OTA_Command_t original_command,
    OTA_ProtocolStatus_t status,
    uint32_t next_offset)
{
    if (!frame)
        return OTA_PROTO_ERROR;

    memset(frame, 0, sizeof(*frame));

    frame->header.magic[0] = OTA_PROTOCOL_MAGIC_0;
    frame->header.magic[1] = OTA_PROTOCOL_MAGIC_1;
    frame->header.version = OTA_PROTOCOL_VERSION;

    frame->header.command =
        (status == OTA_PROTO_OK)
            ? OTA_CMD_ACK
            : OTA_CMD_NACK;

    frame->header.sequence = sequence;
    frame->header.payload_length = 6U;

    frame->payload[0] = (uint8_t)original_command;
    frame->payload[1] = (uint8_t)status;

    write_u32(&frame->payload[2], next_offset);

    return OTA_PROTO_OK;
}

/* Encode compact 5-byte ACK/NACK used by ESP32 */

OTA_ProtocolStatus_t OTA_Protocol_EncodeAck(
    uint8_t type,
    uint32_t sequence,
    uint8_t out[OTA_PROTOCOL_ACK_SIZE])
{
    if (!out)
        return OTA_PROTO_ERROR;

    if (type != OTA_CMD_ACK &&
        type != OTA_CMD_NACK)
        return OTA_PROTO_INVALID_COMMAND;

    out[0] = type;
    write_u32(&out[1], sequence);

    return OTA_PROTO_OK;
}
