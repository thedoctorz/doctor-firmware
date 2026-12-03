#include "../subghz_i.h"
#include "../helpers/subghz_custom_event.h"
#include <lib/subghz/blocks/generic.h>
#include <lib/subghz/protocols/ford_v1_jlr.h>

static char jlr_key_text[33];

static void subghz_scene_jlr_key_text_callback(void* context) {
    SubGhz* subghz = context;
    view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventSceneJlrKeyDone);
}

static void subghz_scene_jlr_key_replay(SubGhz* subghz) {
    notification_message(subghz->notifications, &sequence_error);
    subghz_block_generic_global.hitag2_replay_only = true;
    view_dispatcher_send_custom_event(
        subghz->view_dispatcher, SubGhzCustomEventSceneJlrKeyTxStart);
    scene_manager_previous_scene(subghz->scene_manager);
}

void subghz_scene_jlr_key_on_enter(void* context) {
    SubGhz* subghz = context;
    subghz_ensure_text_input(subghz);

    memset(jlr_key_text, 0, sizeof(jlr_key_text));
    text_input_reset(subghz->text_input);
    text_input_set_header_text(subghz->text_input, "8 hex, empty=replay");
    text_input_set_result_callback(
        subghz->text_input,
        subghz_scene_jlr_key_text_callback,
        subghz,
        jlr_key_text,
        sizeof(jlr_key_text),
        true);
    text_input_set_minimum_length(subghz->text_input, 0);
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdTextInput);
}

bool subghz_scene_jlr_key_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;

    if(event.type == SceneManagerEventTypeCustom &&
       event.event == SubGhzCustomEventSceneJlrKeyDone) {
        uint8_t key[FORD_V1_JLR_KEY_BYTES] = {0};
        FlipperFormat* ff = subghz_get_current_signal_data(subghz);
        if(!ff || !ford_v1_jlr_flipper_parse_key_text(jlr_key_text, key) ||
           !ford_v1_jlr_flipper_accept_key(ff, key)) {
            subghz_scene_jlr_key_replay(subghz);
            return true;
        }
        subghz_block_generic_global.hitag2_replay_only = false;
        view_dispatcher_send_custom_event(
            subghz->view_dispatcher, SubGhzCustomEventSceneJlrKeyTxStart);
        scene_manager_previous_scene(subghz->scene_manager);
        return true;
    }
    return false;
}

void subghz_scene_jlr_key_on_exit(void* context) {
    SubGhz* subghz = context;
    text_input_reset(subghz->text_input);
}
