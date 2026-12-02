
#ifndef OTA_BSDIFF_H_
#define OTA_BSDIFF_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    OTA_BSDIFF_OK = 0,
    OTA_BSDIFF_INVALID_ARGUMENT,
    OTA_BSDIFF_INVALID_PATCH,
    OTA_BSDIFF_FLASH_ERROR,
    OTA_BSDIFF_CRC_ERROR
} OTA_BSDIFF_Status_t;

/*
 * Custom uncompressed BSDiff-style patch.
 *
 * Patch layout:
 *   magic[4] = "BSD1"
 *   output_size : uint32 LE
 *
 * Repeated commands:
 *   old_offset : uint32 LE
 *   diff_len   : uint32 LE
 *   extra_len  : uint32 LE
 *   diff[diff_len]
 *   extra[extra_len]
 *
 * New bytes = old bytes + diff bytes (modulo 256).
 *
 * Old firmware: APP_START_ADDR
 * Patch:        OTA_STAGING_START_ADDR
 * Output:       supplied destination address
 *
 * Destination must be erased before applying.
 * Destination must not overlap the old firmware.
 */

OTA_BSDIFF_Status_t OTA_BSDIFF_Apply(
    uint32_t patch_size,
    uint32_t destination,
    uint32_t output_size
);

#ifdef __cplusplus
}
#endif

#endif
