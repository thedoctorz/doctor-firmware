#include "../subghz_i.h" // IWYU pragma: keep
enum SubmenuIndex {
    SubmenuIndexEmulate,
    SubmenuIndexSaveAsRaw,
    SubmenuIndexEdit,
    SubmenuIndexDelete,
    SubmenuIndexSignalSettings,
    SubmenuIndexSetFrequency,
};

void subghz_scene_saved_menu_submenu_callback(void* context, uint32_t index) {
    SubGhz* subghz = context;
    view_dispatcher_send_custom_event(subghz->view_dispatcher, index);
}

static bool subghz_scene_saved_menu_is_sequence(SubGhz* subghz) {
    FlipperFormat* ff = subghz_txrx_get_fff_data(subghz->txrx);
    if(!ff) return false;
    uint32_t count = 0;
    flipper_format_rewind(ff);
    return flipper_format_read_uint32(ff, "Seq_Count", &count, 1) && count >= 2U && count <= 5U;
}

void subghz_scene_saved_menu_on_enter(void* context) {
    SubGhz* subghz = context;
    subghz_scene_plugin_release(subghz, &subghz->settings_plugin);
    submenu_add_item(
        subghz->submenu,
        "Emulate",
        SubmenuIndexEmulate,
        subghz_scene_saved_menu_submenu_callback,
        subghz);

    if(subghz_txrx_protocol_is_transmittable(subghz->txrx, false) &&
       subghz_txrx_get_decoder(subghz->txrx)->protocol->encoder->yield != NULL) {
        submenu_add_item(
            subghz->submenu,
            "Save as RAW",
            SubmenuIndexSaveAsRaw,
            subghz_scene_saved_menu_submenu_callback,
            subghz);
    }

    submenu_add_item(
        subghz->submenu,
        "Set Frequency",
        SubmenuIndexSetFrequency,
        subghz_scene_saved_menu_submenu_callback,
        subghz);

    submenu_add_item(
        subghz->submenu,
        "Rename",
        SubmenuIndexEdit,
        subghz_scene_saved_menu_submenu_callback,
        subghz);

    submenu_add_item(
        subghz->submenu,
        "Delete",
        SubmenuIndexDelete,
        subghz_scene_saved_menu_submenu_callback,
        subghz);

    if(furi_hal_rtc_is_flag_set(FuriHalRtcFlagDebug)) {
        submenu_add_item(
            subghz->submenu,
            "Signal Settings",
            SubmenuIndexSignalSettings,
            subghz_scene_saved_menu_submenu_callback,
            subghz);
    };

    submenu_set_selected_item(
        subghz->submenu,
        scene_manager_get_scene_state(subghz->scene_manager, SubGhzSceneSavedMenu));

    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdMenu);
}

bool subghz_scene_saved_menu_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubmenuIndexEmulate) {
            scene_manager_set_scene_state(
                subghz->scene_manager, SubGhzSceneSavedMenu, SubmenuIndexEmulate);
            if(subghz_scene_saved_menu_is_sequence(subghz)) {
                subghz->honda_review.summary[0] = '\0';
                subghz->honda_review.sequence = false;
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneTransmitter);
            } else {
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneReceiverInfo);
            }
            return true;
        } else if(event.event == SubmenuIndexSaveAsRaw) {
            scene_manager_set_scene_state(
                subghz->scene_manager, SubGhzSceneSavedMenu, SubGhzCustomEventManagerSetKeyToRaw);
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSaveName);
            return true;
        } else if(event.event == SubmenuIndexSetFrequency) {
            scene_manager_set_scene_state(
                subghz->scene_manager, SubGhzSceneSavedMenu, SubmenuIndexSetFrequency);
            if(subghz_path_is_file(subghz->file_path) && subghz_file_available(subghz)) {
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSetFrequency);
            }
            return true;
        } else if(event.event == SubmenuIndexDelete) {
            scene_manager_set_scene_state(
                subghz->scene_manager, SubGhzSceneSavedMenu, SubmenuIndexDelete);
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneDelete);
            return true;
        } else if(event.event == SubmenuIndexEdit) {
            scene_manager_set_scene_state(
                subghz->scene_manager, SubGhzSceneSavedMenu, SubmenuIndexEdit);
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSaveName);
            return true;
        } else if(event.event == SubmenuIndexSignalSettings) {
            scene_manager_set_scene_state(
                subghz->scene_manager, SubGhzSceneSavedMenu, SubmenuIndexSignalSettings);
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSignalSettings);
            return true;
        }
    }
    return false;
}

void subghz_scene_saved_menu_on_exit(void* context) {
    SubGhz* subghz = context;
    submenu_reset(subghz->submenu);
}
