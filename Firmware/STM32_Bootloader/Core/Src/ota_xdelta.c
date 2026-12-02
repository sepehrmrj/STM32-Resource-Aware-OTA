#include "ota_xdelta.h"
#include "boot_config.h"
#include "flash_manager.h"
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define OUT_BUF_SIZE 256U
static uint8_t outbuf[OUT_BUF_SIZE];
static uint32_t out_count, out_total, out_address, out_expected;
static bool output_init(uint32_t patch_size, uint32_t destination, uint32_t output_size) {
    if (patch_size < 8U || patch_size > OTA_DELTA_PATCH_MAX_SIZE ||
        output_size < 8U || output_size > OTA_DELTA_OUTPUT_SIZE ||
        destination != OTA_DELTA_OUTPUT_ADDR) return false;
    out_count = out_total = 0U; out_address = destination; out_expected = output_size;
    return true;
}
static bool emit(uint8_t value) {
    if (out_total >= out_expected) return false;
    outbuf[out_count++] = value; out_total++;
    if (out_count == OUT_BUF_SIZE) {
        if (FlashManager_Write(out_address, outbuf, out_count) != FLASH_MGR_OK) return false;
        out_address += out_count; out_count = 0U;
    }
    return true;
}
static bool flush_output(void) {
    if (out_total != out_expected) return false;
    if (out_count && FlashManager_Write(out_address, outbuf, out_count) != FLASH_MGR_OK) return false;
    return true;
}
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
}

OTA_XDELTA_Status_t OTA_XDELTA_Apply(uint32_t patch_size, uint32_t destination,
                                     uint32_t output_size) {
    if (!output_init(patch_size, destination, output_size)) return OTA_XDELTA_INVALID_ARGUMENT;
    const uint8_t *patch=(const uint8_t *)(uintptr_t)OTA_STAGING_START_ADDR;
    if (memcmp(patch,"XDL1",4)!=0 || rd32(patch+4)!=output_size) return OTA_XDELTA_INVALID_PATCH;
    uint32_t pos=8;
    while (out_total < output_size) {
        if (pos>=patch_size) return OTA_XDELTA_INVALID_PATCH;
        uint8_t cmd=patch[pos++];
        if (cmd==0) {
            if (patch_size-pos<4) return OTA_XDELTA_INVALID_PATCH;
            uint32_t len=rd32(patch+pos); pos+=4;
            if (!len || len>patch_size-pos || len>output_size-out_total) return OTA_XDELTA_INVALID_PATCH;
            for (uint32_t i=0;i<len;i++)
                if (!emit(patch[pos+i])) return OTA_XDELTA_FLASH_ERROR;
            pos+=len;
        } else if (cmd==1) {
            if (patch_size-pos<8) return OTA_XDELTA_INVALID_PATCH;
            uint32_t old=rd32(patch+pos), len=rd32(patch+pos+4); pos+=8;
            if (!len || len>output_size-out_total || old>APP_MAX_SIZE ||
                len>APP_MAX_SIZE-old) return OTA_XDELTA_INVALID_PATCH;
            for (uint32_t i=0;i<len;i++) {
                uint8_t b=*(const volatile uint8_t *)(uintptr_t)(APP_START_ADDR+old+i);
                if (!emit(b)) return OTA_XDELTA_FLASH_ERROR;
            }
        } else return OTA_XDELTA_INVALID_PATCH;
    }
    if (pos!=patch_size) return OTA_XDELTA_INVALID_PATCH;
    return flush_output()?OTA_XDELTA_OK:OTA_XDELTA_FLASH_ERROR;
}
