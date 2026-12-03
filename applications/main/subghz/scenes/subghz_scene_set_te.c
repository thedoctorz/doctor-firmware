#include <subghz/subghz_i.h>
#include <subghz/helpers/subghz_txrx_create_protocol_key.h>

#include <gui/modules/number_input.h>

static NumberInput* subghz_set_te_input = NULL;

static void subghz_scene_set_te_number_input_callback(void* context, int32_t number) {
    SubGhz* subghz = context;

    subghz->gen_info->data.te = (uint32_t)number;
    view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventNumberInputDone);
}

void subghz_scene_set_te_on_enter(void* context) {
    SubGhz* subghz = context;
    furi_assert(subghz->gen_info->type == GenData);
    furi_assert(!subghz_set_te_input);

    furi_assert(subghz->gen_info->data.te_min < subghz->gen_info->data.te_max);

    subghz_set_te_input = number_input_alloc();
    number_input_set_header_text(subghz_set_te_input, "Enter TE in us");
    number_input_set_result_callback(
        subghz_set_te_input,
        subghz_scene_set_te_number_input_callback,
        subghz,
        (int32_t)subghz->gen_info->data.te,
        subghz->gen_info->data.te_min,
        subghz->gen_info->data.te_max);

    view_dispatcher_add_view(
        subghz->view_dispatcher,
        SubGhzViewIdNumberInput,
        number_input_get_view(subghz_set_te_input));
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdNumberInput);
}

bool subghz_scene_set_te_on_event(void* context, SceneManagerEvent event) {
    SubGhz* subghz = context;

    if((event.type != SceneManagerEventTypeCustom) ||
       (event.event != SubGhzCustomEventNumberInputDone)) {
        return false;
    }

    if(subghz->gen_info->data.gt) {
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSetGt);
        return true;
    }

    if(!subghz_txrx_gen_data_protocol_and_te(
           subghz->txrx,
           subghz->gen_info->mod,
           subghz->gen_info->freq,
           subghz->gen_info->data.name,
           subghz->gen_info->data.key,
           subghz->gen_info->data.bits,
           subghz->gen_info->data.te,
           subghz->gen_info->data.gt)) {
        furi_string_set(subghz->error_str, "Function requires\nan SD card with\nfresh databases.");
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneShowError);
        return true;
    }

    subghz_file_name_clear(subghz);
    scene_manager_set_scene_state(
        subghz->scene_manager, SubGhzSceneSaveName, SubGhzCustomEventManagerSet);
    scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSaveName);
    return true;
}

void subghz_scene_set_te_on_exit(void* context) {
    SubGhz* subghz = context;
    furi_assert(subghz_set_te_input);

    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdWidget);
    view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdNumberInput);
    number_input_free(subghz_set_te_input);
    subghz_set_te_input = NULL;
}
