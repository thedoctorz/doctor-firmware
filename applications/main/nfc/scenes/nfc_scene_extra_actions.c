#include "../nfc_app_i.h"

enum SubmenuIndex {
    SubmenuIndexReadCardType,
    SubmenuIndexMfClassicKeys,
    SubmenuIndexMfUltralightCKeys,
    SubmenuIndexMfUltralightAesKeys,
    SubmenuIndexMfPlusKeys,
    SubmenuIndexMfUltralightUnlock,
    SubmenuIndexSlixUnlock,
    SubmenuIndexExternalAppStart,
};

static const struct {
    const char* name;
    const char* path;
} nfc_external_apps[] = {
    {"Passport Reader", EXT_PATH("apps/NFC/passy.fap")},
    {"PicoPass", EXT_PATH("apps/NFC/picopass.fap")},
    {"NFC Magic", EXT_PATH("apps/NFC/nfc_magic.fap")},
    {"NFC Sniffer", EXT_PATH("apps/NFC/nfc_sniffer.fap")},
    {"MFKey", NFC_MFKEY32_APP_PATH},
};

void nfc_scene_extra_actions_submenu_callback(void* context, uint32_t index) {
    NfcApp* instance = context;

    view_dispatcher_send_custom_event(instance->view_dispatcher, index);
}

void nfc_scene_extra_actions_on_enter(void* context) {
    NfcApp* instance = context;
    Submenu* submenu = instance->submenu;

    submenu_add_item(
        submenu,
        "Read Specific Card Type",
        SubmenuIndexReadCardType,
        nfc_scene_extra_actions_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "MIFARE Classic Keys",
        SubmenuIndexMfClassicKeys,
        nfc_scene_extra_actions_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "MIFARE Plus Keys",
        SubmenuIndexMfPlusKeys,
        nfc_scene_extra_actions_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "MIFARE Ultralight C Keys",
        SubmenuIndexMfUltralightCKeys,
        nfc_scene_extra_actions_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "MIFARE UL AES Keys",
        SubmenuIndexMfUltralightAesKeys,
        nfc_scene_extra_actions_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "Unlock NTAG/Ultralight",
        SubmenuIndexMfUltralightUnlock,
        nfc_scene_extra_actions_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "Unlock SLIX-L",
        SubmenuIndexSlixUnlock,
        nfc_scene_extra_actions_submenu_callback,
        instance);
    for(size_t i = 0; i < COUNT_OF(nfc_external_apps); i++) {
        if(storage_file_exists(instance->storage, nfc_external_apps[i].path)) {
            submenu_add_item(
                submenu,
                nfc_external_apps[i].name,
                SubmenuIndexExternalAppStart + i,
                nfc_scene_extra_actions_submenu_callback,
                instance);
        }
    }
    submenu_set_selected_item(
        submenu, scene_manager_get_scene_state(instance->scene_manager, NfcSceneExtraActions));
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewMenu);

    nfc_protocol_support_release_idle(instance);
}

bool nfc_scene_extra_actions_on_event(void* context, SceneManagerEvent event) {
    NfcApp* instance = context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubmenuIndexMfClassicKeys) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneMfClassicKeys);
            consumed = true;
        } else if(event.event == SubmenuIndexMfUltralightCKeys) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneMfUltralightCKeys);
            consumed = true;
        } else if(event.event == SubmenuIndexMfUltralightAesKeys) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneMfUltralightAesKeys);
            consumed = true;
        } else if(event.event == SubmenuIndexMfPlusKeys) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneMfPlusKeys);
            consumed = true;
        } else if(event.event == SubmenuIndexMfUltralightUnlock) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneMfUltralightUnlockMenu);
            consumed = true;
        } else if(event.event == SubmenuIndexReadCardType) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSelectProtocol);
            consumed = true;
        } else if(event.event == SubmenuIndexSlixUnlock) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSlixUnlockMenu);
            consumed = true;
        } else if(
            event.event >= SubmenuIndexExternalAppStart &&
            event.event < SubmenuIndexExternalAppStart + COUNT_OF(nfc_external_apps)) {
            nfc_app_run_external(
                instance, nfc_external_apps[event.event - SubmenuIndexExternalAppStart].path);
            consumed = true;
        }
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneExtraActions, event.event);
    }

    return consumed;
}

void nfc_scene_extra_actions_on_exit(void* context) {
    NfcApp* instance = context;

    submenu_reset(instance->submenu);
}
