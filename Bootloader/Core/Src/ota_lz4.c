/*
 * ota_lz4.c
 *
 *  Created on: Nov 4, 2026
 *      Author: USER
 */



#include "ota_lz4.h"
#include "boot_config.h"
#include "flash_manager.h"
#include <stdint.h>
#include <stddef.h>

#define LZ4_BUFFER_SIZE 256U

typedef struct {
    const uint8_t *source;
    uint32_t source_size;
    uint32_t input_pos;
    uint32_t output_size;
    uint32_t output_pos;
    uint32_t buffered;
    uint8_t buffer[LZ4_BUFFER_SIZE];
} LZ4_Context_t;

static bool lz4_read(LZ4_Context_t *c, uint8_t *v)
{
    if (c->input_pos >= c->source_size) return false;
    *v = c->source[c->input_pos++];
    return true;
}

static bool lz4_length(LZ4_Context_t *c, uint32_t base, uint32_t *out)
{
    uint8_t extra;
    uint32_t n = base;
    if (base == 15U) {
        do {
            if (!lz4_read(c, &extra)) return false;
            if (n > UINT32_MAX - extra) return false;
            n += extra;
        } while (extra == 255U);
    }
    *out = n;
    return true;
}

static bool lz4_flush(LZ4_Context_t *c)
{
    if (c->buffered == 0U) return true;
    uint32_t address = APP_START_ADDR + (c->output_pos - c->buffered);
    if (FlashManager_Write(address, c->buffer, c->buffered) != FLASH_MGR_OK)
        return false;
    c->buffered = 0U;
    return true;
}

static bool lz4_emit(LZ4_Context_t *c, uint8_t value)
{
    if (c->output_pos >= c->output_size) return false;
    c->buffer[c->buffered++] = value;
    c->output_pos++;
    if (c->buffered == LZ4_BUFFER_SIZE) return lz4_flush(c);
    return true;
}

static uint8_t lz4_history(const LZ4_Context_t *c, uint32_t position)
{
    uint32_t flushed = c->output_pos - c->buffered;
    if (position >= flushed) return c->buffer[position - flushed];
    return *(const volatile uint8_t *)(uintptr_t)(APP_START_ADDR + position);
}

OTA_LZ4_Status_t OTA_LZ4_DecodeToApplication(uint32_t compressed_size,
                                              uint32_t output_size)
{
    if (compressed_size == 0U || compressed_size > OTA_STAGING_SIZE ||
        output_size < 8U || output_size > FIRMWARE_MAX_SIZE ||
        output_size > APP_MAX_SIZE)
        return OTA_LZ4_BAD_ARGUMENT;

    LZ4_Context_t c = {0};
    c.source = (const uint8_t *)(uintptr_t)OTA_STAGING_START_ADDR;
    c.source_size = compressed_size;
    c.output_size = output_size;

    while (c.input_pos < c.source_size) {
        uint8_t token;
        uint32_t literals, matches;
        if (!lz4_read(&c, &token)) return OTA_LZ4_INVALID_STREAM;
        if (!lz4_length(&c, (uint32_t)(token >> 4), &literals))
            return OTA_LZ4_INVALID_STREAM;
        if (literals > c.source_size - c.input_pos)
            return OTA_LZ4_INVALID_STREAM;
        if (literals > c.output_size - c.output_pos)
            return OTA_LZ4_OUTPUT_OVERFLOW;

        for (uint32_t i = 0U; i < literals; ++i) {
            uint8_t b;
            if (!lz4_read(&c, &b)) return OTA_LZ4_INVALID_STREAM;
            if (!lz4_emit(&c, b)) return OTA_LZ4_FLASH_ERROR;
        }

        /* A final literals-only sequence ends the raw LZ4 block. */
        if (c.input_pos == c.source_size) {
            if (c.output_pos != c.output_size)
                return OTA_LZ4_INVALID_STREAM;
            return lz4_flush(&c) ? OTA_LZ4_OK : OTA_LZ4_FLASH_ERROR;
        }

        uint8_t lo, hi;
        if (!lz4_read(&c, &lo) || !lz4_read(&c, &hi))
            return OTA_LZ4_INVALID_STREAM;
        uint32_t offset = (uint32_t)lo | ((uint32_t)hi << 8);
        if (offset == 0U || offset > c.output_pos)
            return OTA_LZ4_INVALID_STREAM;
        if (!lz4_length(&c, (uint32_t)(token & 15U), &matches))
            return OTA_LZ4_INVALID_STREAM;
        if (matches > UINT32_MAX - 4U) return OTA_LZ4_INVALID_STREAM;
        matches += 4U;
        if (matches > c.output_size - c.output_pos)
            return OTA_LZ4_OUTPUT_OVERFLOW;

        for (uint32_t i = 0U; i < matches; ++i) {
            /* Recompute each time to support overlapping LZ4 matches. */
            uint8_t b = lz4_history(&c, c.output_pos - offset);
            if (!lz4_emit(&c, b)) return OTA_LZ4_FLASH_ERROR;
        }
    }
    return OTA_LZ4_INVALID_STREAM;
}
