
#ifndef OTA_LZ4_H_
#define OTA_LZ4_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Decoder for ONE raw LZ4 block (not an .lz4 framed stream).
 * The PC must compress the complete image as a single raw LZ4 block.
 * Input must already reside in staging Flash.
 * The destination must be ERASED before calling OTA_LZ4_DecodeToApplication.
 * No heap allocation; uses a 256-byte output buffer.
 */
typedef enum {
    OTA_LZ4_OK = 0,
    OTA_LZ4_BAD_ARGUMENT,
    OTA_LZ4_INVALID_STREAM,
    OTA_LZ4_OUTPUT_OVERFLOW,
    OTA_LZ4_FLASH_ERROR
} OTA_LZ4_Status_t;

OTA_LZ4_Status_t OTA_LZ4_DecodeToApplication(uint32_t compressed_size,
                                              uint32_t output_size);

#ifdef __cplusplus
}
#endif
#endif /* OTA_LZ4_H_ */
