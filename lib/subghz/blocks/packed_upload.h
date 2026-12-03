#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <furi.h>
#include <lib/toolbox/level_duration.h>
#include "encoder.h"
#include "generic.h"

#define SUBGHZ_PACKED_UPLOAD_MAX_DURATION 0x7FFFu

typedef struct {
    uint16_t* data;
    size_t capacity;
    LevelDuration* unpacked;
} SubGhzPackedUpload;

static inline void subghz_packed_upload_alloc(SubGhzPackedUpload* packed, size_t capacity) {
    packed->data = malloc(capacity * sizeof(uint16_t));
    packed->capacity = capacity;
    packed->unpacked = NULL;
}

static inline void subghz_packed_upload_free(SubGhzPackedUpload* packed) {
    free(packed->data);
    free(packed->unpacked);
    packed->data = NULL;
    packed->unpacked = NULL;
    packed->capacity = 0;
}

static inline size_t subghz_packed_upload_put(
    SubGhzPackedUpload* packed,
    size_t index,
    bool level,
    uint32_t duration) {
    const uint16_t level_bit = level ? 0x8000u : 0u;
    while(duration > SUBGHZ_PACKED_UPLOAD_MAX_DURATION) {
        if(index >= packed->capacity) return index;
        packed->data[index++] = level_bit | SUBGHZ_PACKED_UPLOAD_MAX_DURATION;
        duration -= SUBGHZ_PACKED_UPLOAD_MAX_DURATION;
    }
    if(index < packed->capacity) packed->data[index++] = level_bit | (uint16_t)duration;
    return index;
}

static inline LevelDuration subghz_packed_upload_get(const SubGhzPackedUpload* packed, size_t i) {
    const uint16_t value = packed->data[i];
    return level_duration_make(value & 0x8000u, value & SUBGHZ_PACKED_UPLOAD_MAX_DURATION);
}

static inline LevelDuration subghz_packed_upload_yield(
    SubGhzProtocolBlockEncoder* encoder,
    const SubGhzPackedUpload* packed) {
    if(encoder->repeat == 0 || !encoder->is_running || encoder->size_upload == 0) {
        encoder->is_running = false;
        return level_duration_reset();
    }
    LevelDuration ret = subghz_packed_upload_get(packed, encoder->front);
    if(++encoder->front == encoder->size_upload) {
        if(!subghz_block_generic_global.endless_tx) encoder->repeat--;
        encoder->front = 0;
    }
    return ret;
}

static inline bool subghz_packed_upload_unpack(
    SubGhzPackedUpload* packed,
    size_t count,
    const LevelDuration** upload,
    size_t* size) {
    if(!packed->data || count == 0) return false;
    free(packed->unpacked);
    packed->unpacked = NULL;

    if(memmgr_heap_get_max_free_block() < count * sizeof(LevelDuration) + 4096) return false;
    packed->unpacked = malloc(count * sizeof(LevelDuration));
    for(size_t i = 0; i < count; i++)
        packed->unpacked[i] = subghz_packed_upload_get(packed, i);
    *upload = packed->unpacked;
    *size = count;
    return true;
}
