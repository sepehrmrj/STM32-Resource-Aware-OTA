
#ifndef OTA_XDELTA_H_
#define OTA_XDELTA_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    OTA_XDELTA_OK = 0,
    OTA_XDELTA_INVALID_ARGUMENT,
    OTA_XDELTA_INVALID_PATCH,
    OTA_XDELTA_FLASH_ERROR
} OTA_XDELTA_Status_t;

/*
 * Custom XDelta-style format:
 *
 * Header:
 *   "XDL1"          4 bytes
 *   output_size     uint32 little-endian
 *
 * Commands:
 *   0x00 ADD:
 *       length      uint32 LE
 *       literal data[length]
 *
 *   0x01 COPY:
 *       old_offset  uint32 LE
 *       length      uint32 LE
 *
 * COPY reads from the old firmware at APP_START_ADDR.
 * ADD writes literal data from the patch.
 *
 * Patch is stored at OTA_STAGING_START_ADDR.
 * Destination must be erased and must not overlap
 * either the old firmware or the staged patch.
 */

OTA_XDELTA_Status_t OTA_XDELTA_Apply(
    uint32_t patch_size,
    uint32_t destination,
    uint32_t output_size
);

#ifdef __cplusplus
}
#endif

#endif
