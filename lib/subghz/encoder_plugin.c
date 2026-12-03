#include "encoder_plugin.h"
#include "blocks/custom_btn_i.h"

#include <flipper_application/flipper_application.h>
#include <loader/firmware_api/firmware_api.h>
#include <storage/storage.h>

#define TAG                             "SubGhzEncoderPlugin"
#define ENCODER_PLUGIN_DIRECTORY        EXT_PATH("apps_data/subghz/plugins/")
#define ENCODER_PLUGIN_MIN_FREE_MAPPED  (12 * 1024)
#define ENCODER_PLUGIN_MIN_BLOCK_MAPPED (3 * 1024)

static bool encoder_plugin_in_use;

SubGhzProtocolStatus subghz_encoder_plugin_deserialize(
    const char* id,
    void* context,
    FlipperFormat* format,
    size_t extra_heap,
    uint8_t (*select_button)(uint8_t)) {
    furi_check(context);

    if(memmgr_get_free_heap() < SUBGHZ_ENCODER_PLUGIN_MIN_FREE + extra_heap ||
       memmgr_heap_get_max_free_block() < SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK + extra_heap) {
        FURI_LOG_W(TAG, "Insufficient heap for %s", id);
        return SubGhzProtocolStatusErrorEncoderNoMemory;
    }

    {
        FURI_CRITICAL_ENTER();
        const bool busy = encoder_plugin_in_use;
        encoder_plugin_in_use = true;
        FURI_CRITICAL_EXIT();
        if(busy) return SubGhzProtocolStatusErrorEncoderUnavailable;
    }

    const SubGhzEncoderPluginHost host = {
        .set_original_button = subghz_custom_btn_set_original,
        .set_max_button = subghz_custom_btn_set_max,
        .select_button = select_button,
    };
    char path[96];
    snprintf(path, sizeof(path), "%s%s.fal", ENCODER_PLUGIN_DIRECTORY, id);

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FlipperApplication* app = flipper_application_alloc(storage, firmware_api_interface);
    SubGhzProtocolStatus status = SubGhzProtocolStatusErrorEncoderUnavailable;
    do {
        const FlipperApplicationPreloadStatus preload = flipper_application_preload(app, path);
        if(preload != FlipperApplicationPreloadStatusSuccess) {
            FURI_LOG_W(TAG, "%s preload failed (%d)", id, preload);
            if(preload == FlipperApplicationPreloadStatusNotEnoughMemory) {
                status = SubGhzProtocolStatusErrorEncoderNoMemory;
            }
            break;
        }
        if(!flipper_application_is_plugin(app) ||
           flipper_application_map_to_memory(app) != FlipperApplicationLoadStatusSuccess) {
            break;
        }

        if(memmgr_get_free_heap() < ENCODER_PLUGIN_MIN_FREE_MAPPED ||
           memmgr_heap_get_max_free_block() < ENCODER_PLUGIN_MIN_BLOCK_MAPPED + extra_heap) {
            FURI_LOG_W(TAG, "Insufficient heap after mapping %s", id);
            status = SubGhzProtocolStatusErrorEncoderNoMemory;
            break;
        }

        const FlipperAppPluginDescriptor* descriptor =
            flipper_application_plugin_get_descriptor(app);
        if(!descriptor || !descriptor->appid || strcmp(descriptor->appid, id) != 0 ||
           descriptor->ep_api_version != SUBGHZ_ENCODER_PLUGIN_API_VERSION) {
            break;
        }

        const SubGhzEncoderPlugin* plugin = descriptor->entry_point;
        if(plugin && plugin->deserialize) {
            status = plugin->deserialize(context, format, &host);
        }
    } while(false);
    flipper_application_free(app);
    furi_record_close(RECORD_STORAGE);

    {
        FURI_CRITICAL_ENTER();
        encoder_plugin_in_use = false;
        FURI_CRITICAL_EXIT();
    }

    if(status == SubGhzProtocolStatusErrorEncoderUnavailable) {
        FURI_LOG_W(TAG, "%s unavailable", id);
    }
    return status;
}
