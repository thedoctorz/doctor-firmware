#include "../nfc_app_i.h"

void nfc_scene_file_select_on_enter(void* context) {
    NfcApp* instance = context;

    // Reached after saving a card too, with its protocol plugin (the read build
    // after a read or generate) and data still resident. The browser needs
    // neither: picking a file replaces the card and cancelling returns to Start,
    // which clears it anyway. Release both so browsing (and anything that
    // connects meanwhile, like qFlipper) has the memory.
    nfc_device_clear(instance->nfc_device);
    nfc_protocol_support_release_idle(instance);

    if(nfc_load_from_file_select(instance)) {
        scene_manager_next_scene(instance->scene_manager, NfcSceneSavedMenu);
    } else {
        scene_manager_previous_scene(instance->scene_manager);
    }
}

bool nfc_scene_file_select_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);
    bool consumed = false;
    return consumed;
}

void nfc_scene_file_select_on_exit(void* context) {
    UNUSED(context);
}
