#ifndef OTA_PROTOCOL_H_
#define OTA_PROTOCOL_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Protocol configuration */

#define OTA_PROTOCOL_VERSION        1U
#define OTA_PROTOCOL_MAGIC          0xA55AU
#define OTA_PROTOCOL_MAGIC_SIZE     2U
#define OTA_PROTOCOL_MAGIC_0        0x5AU
#define OTA_PROTOCOL_MAGIC_1        0xA5U

#define OTA_PROTOCOL_HEADER_SIZE    12U
#define OTA_PROTOCOL_CRC_SIZE       4U
#define OTA_PROTOCOL_MAX_PAYLOAD    1024U

#define OTA_PROTOCOL_MAX_FRAME_SIZE \
    (OTA_PROTOCOL_HEADER_SIZE + \
     OTA_PROTOCOL_MAX_PAYLOAD + \
     OTA_PROTOCOL_CRC_SIZE)

#define OTA_PROTOCOL_ACK_SIZE       5U
#define OTA_DATA_OFFSET_SIZE        0U
#define OTA_DATA_MAX_BYTES          OTA_PROTOCOL_MAX_PAYLOAD

/* Manifest configuration */

#define OTA_MANIFEST_LEGACY_SIZE    4U
#define OTA_MANIFEST_SIZE           20U
#define OTA_MANIFEST_VERSION        1U
#define OTA_MANIFEST_FLAG_NONE      0U

/* OTA commands */

typedef enum
{
    OTA_CMD_HELLO        = 0x00,
    OTA_CMD_START_UPDATE = 0x01,
    OTA_CMD_DATA         = 0x02,
    OTA_CMD_END_UPDATE   = 0x03,
    OTA_CMD_ABORT        = 0x04,
    OTA_CMD_GET_STATUS   = 0x05,
    OTA_CMD_ACK          = 0x06,
    OTA_CMD_NACK         = 0x15,
    OTA_CMD_STATUS       = 0x16,
    OTA_CMD_PROBE        = 0x07

} OTA_Command_t;

/* OTA update methods */

typedef enum
{
    OTA_METHOD_FULL       = 0,
    OTA_METHOD_COMPRESSED = 1,
    OTA_METHOD_BSDIFF     = 2,
    OTA_METHOD_XDELTA     = 3

} OTA_Method_t;

/* Protocol status */

typedef enum
{
    OTA_PROTO_OK = 0,
    OTA_PROTO_ERROR,
    OTA_PROTO_INVALID_MAGIC,
    OTA_PROTO_INVALID_VERSION,
    OTA_PROTO_INVALID_COMMAND,
    OTA_PROTO_INVALID_LENGTH,
    OTA_PROTO_CRC_ERROR,
    OTA_PROTO_SEQUENCE_ERROR,
    OTA_PROTO_TIMEOUT,
    OTA_PROTO_BUSY,
    OTA_PROTO_FLASH_ERROR,
    OTA_PROTO_UNSUPPORTED_METHOD,
    OTA_PROTO_INVALID_FIRMWARE

} OTA_ProtocolStatus_t;

/* Frame header */

typedef struct
{
    uint8_t magic[2];
    uint8_t version;
    uint8_t command;

    uint32_t sequence;
    uint32_t payload_length;

} OTA_FrameHeader_t;

/* Complete frame */

typedef struct
{
    OTA_FrameHeader_t header;

    uint8_t payload[OTA_PROTOCOL_MAX_PAYLOAD];

    uint32_t crc32;

} OTA_Frame_t;

/* OTA manifest */

typedef struct
{
    OTA_Method_t method;

    uint8_t manifest_version;
    uint16_t flags;

    uint32_t transfer_size;
    uint32_t output_size;

    uint32_t output_crc32;
    uint32_t base_crc32;

} OTA_Manifest_t;

/* Function declarations */

void OTA_Protocol_Init(void);

bool OTA_Protocol_IsValidCommand(
    uint8_t command
);

uint32_t OTA_Protocol_CRC32(
    const uint8_t *data,
    size_t length
);

OTA_ProtocolStatus_t OTA_Protocol_Encode(
    const OTA_Frame_t *frame,
    uint8_t *output,
    size_t capacity,
    size_t *output_length
);

OTA_ProtocolStatus_t OTA_Protocol_Decode(
    const uint8_t *input,
    size_t input_length,
    OTA_Frame_t *frame
);

OTA_ProtocolStatus_t OTA_Protocol_ParseManifest(
    const uint8_t *data,
    size_t length,
    OTA_Manifest_t *manifest
);

OTA_ProtocolStatus_t OTA_Protocol_BuildAck(
    OTA_Frame_t *frame,
    uint32_t sequence,
    OTA_Command_t original_command,
    OTA_ProtocolStatus_t status,
    uint32_t next_offset
);

OTA_ProtocolStatus_t OTA_Protocol_EncodeAck(
    uint8_t type,
    uint32_t sequence,
    uint8_t out[OTA_PROTOCOL_ACK_SIZE]
);

#ifdef __cplusplus
}
#endif
#endif /* OTA_PROTOCOL_H_ */
