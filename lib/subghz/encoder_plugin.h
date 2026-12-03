#pragma once

#include "types.h"

#define SUBGHZ_ENCODER_PLUGIN_API_VERSION 2

#define SUBGHZ_ENCODER_PLUGIN_MIN_FREE  (20 * 1024)
#define SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK (8 * 1024)
#define SUBGHZ_ENCODER_PLUGIN_EXTRA_HEAP (4 * 1024)

typedef struct {
    void (*set_original_button)(uint8_t);
    void (*set_max_button)(uint8_t);
    uint8_t (*select_button)(uint8_t);
} SubGhzEncoderPluginHost;

typedef struct {
    SubGhzProtocolStatus (*deserialize)(
        void* context,
        FlipperFormat* format,
        const SubGhzEncoderPluginHost* host);
} SubGhzEncoderPlugin;

SubGhzProtocolStatus subghz_encoder_plugin_deserialize(
    const char* id,
    void* context,
    FlipperFormat* format,
    size_t extra_heap,
    uint8_t (*select_button)(uint8_t));

#ifdef SUBGHZ_ENCODER_PLUGIN_BUILD
#define SUBGHZ_EXTERNAL_ENCODER_WITH_HEAP(protocol, extra) \
    SubGhzProtocolStatus subghz_protocol_encoder_##protocol##_deserialize
#else
#define SUBGHZ_EXTERNAL_ENCODER_WITH_HEAP(protocol, extra)                                  \
    SubGhzProtocolStatus subghz_protocol_encoder_##protocol##_deserialize(                   \
        void* context, FlipperFormat* format) {                                              \
        return subghz_encoder_plugin_deserialize(                                           \
            #protocol "_encoder", context, format, extra, NULL);                            \
    }                                                                                       \
    static SubGhzProtocolStatus __attribute__((unused)) protocol##_encoder_deserialize_impl
#endif

#define SUBGHZ_EXTERNAL_ENCODER(protocol) SUBGHZ_EXTERNAL_ENCODER_WITH_HEAP(protocol, 0)

static inline LevelDuration* subghz_encoder_alloc_upload(size_t count) {
    const size_t bytes = count * sizeof(LevelDuration);
    furi_kernel_lock();
    LevelDuration* upload = NULL;
    if(memmgr_heap_get_max_free_block() >= bytes + 16) {
        upload = malloc(bytes);
    }
    furi_kernel_unlock();
    return upload;
}
