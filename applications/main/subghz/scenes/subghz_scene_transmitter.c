#include "../subghz_i.h"
#include "../views/transmitter.h"
#include <dolphin/dolphin.h>
#include <lib/subghz/protocols/hitag2.h>
#include <lib/subghz/protocols/ford_v1_jlr.h>

#include <lib/subghz/blocks/custom_btn.h>

#include <lib/subghz/devices/devices.c>
#include "applications/main/subghz/helpers/subghz_txrx_i.h"
#include "lib/subghz/blocks/generic.h"

#define TAG "SubGhzSceneTransmitter"

static bool
    subghz_scene_transmitter_read_uint32(FlipperFormat* ff, const char* key, uint32_t* value) {
    flipper_format_rewind(ff);
    return flipper_format_read_uint32(ff, key, value, 1);
}

static void subghz_scene_transmitter_configure_button_map(FlipperFormat* ff) {
    FuriString* protocol = furi_string_alloc();
    uint32_t type = 0;
    uint32_t rolling = 0;
    uint32_t jlr = 0;

    if(flipper_format_rewind(ff) && flipper_format_read_string(ff, "Protocol", protocol)) {
        subghz_scene_transmitter_read_uint32(ff, "Type", &type);
        subghz_scene_transmitter_read_uint32(ff, "Rolling", &rolling);
        subghz_scene_transmitter_read_uint32(ff, "JLR", &jlr);
        const char* map_name = jlr ? SUBGHZ_PROTOCOL_FORD_V1_JLR_NAME :
                                     furi_string_get_cstr(protocol);
        subghz_custom_btn_configure_map(
            map_name,
            type,
            rolling ? SUBGHZ_CUSTOM_BTN_PROTOCOL_ROLL : SUBGHZ_CUSTOM_BTN_PROTOCOL_NONE);
    } else {
        subghz_custom_btn_map_reset();
    }

    furi_string_free(protocol);
}

static void subghz_scene_transmitter_apply_selected_button(FlipperFormat* ff) {
    SubGhzCustomButtonMapItem item;
    if(!subghz_custom_btn_map_get(subghz_custom_btn_get(), &item)) return;

    uint32_t btn = item.code;
    flipper_format_rewind(ff);
    flipper_format_insert_or_update_uint32(ff, "Btn", &btn, 1);
}

static bool subghz_scene_transmitter_has_sequence(FlipperFormat* ff) {
    uint32_t count = 0;
    uint32_t presses = 0;
    if(!ff) return false;
    flipper_format_rewind(ff);
    if(!flipper_format_get_value_count(ff, "Seq_Count", &count) || count != 1U) return false;
    flipper_format_rewind(ff);
    return flipper_format_read_uint32(ff, "Seq_Count", &presses, 1) && presses >= 2U &&
           presses <= 5U;
}

static void subghz_scene_transmitter_rebuild_sequence_summary(SubGhz* subghz, FlipperFormat* ff) {
    uint32_t count = 0;
    flipper_format_rewind(ff);
    if(!flipper_format_read_uint32(ff, "Seq_Count", &count, 1) || count < 2U || count > 5U) return;
    uint32_t n = 0;
    flipper_format_rewind(ff);
    if(!flipper_format_get_value_count(ff, "Seq_Frame2", &n) || n != 17U * count) return;
    uint8_t frames[5 * 17];
    flipper_format_rewind(ff);
    if(!flipper_format_read_hex(ff, "Seq_Frame2", frames, (uint16_t)(17U * count))) return;
    const uint8_t* f0 = frames;
    const uint8_t* fl = frames + 17U * (count - 1U);
    const uint32_t serial = ((uint32_t)f0[4] << 24) | ((uint32_t)f0[5] << 16) |
                            ((uint32_t)f0[6] << 8) | f0[7];
    const uint16_t c0 = ((uint16_t)f0[10] << 8) | f0[11];
    const uint16_t cl = ((uint16_t)fl[10] << 8) | fl[11];
    snprintf(
        subghz->honda_review.summary,
        sizeof(subghz->honda_review.summary),
        "Honda Rollback x%lu\r\nSn:%08lX\r\nCnt:%04X-%04X\r\n",
        (unsigned long)count,
        (unsigned long)serial,
        c0,
        cl);
    for(uint32_t i = 0; i < count; i++)
        subghz->honda_review.commands[i] = frames[17U * i + 8U];
    subghz->honda_review.command_count = (uint8_t)count;
}

static void subghz_scene_transmitter_restore_original_button(FlipperFormat* ff) {
    if(!subghz_custom_btn_map_is_available() || !subghz_custom_btn_has_original()) return;

    uint32_t btn = subghz_custom_btn_get_original();
    flipper_format_rewind(ff);
    flipper_format_insert_or_update_uint32(ff, "Btn", &btn, 1);
}

void subghz_scene_transmitter_callback(SubGhzCustomEvent event, void* context) {
    furi_assert(context);
    SubGhz* subghz = context;
    view_dispatcher_send_custom_event(subghz->view_dispatcher, event);
}

bool subghz_scene_transmitter_update_data_show(void* context) {
    SubGhz* subghz = context;
    bool ret = false;
    SubGhzProtocolDecoderBase* decoder = subghz_txrx_get_decoder(subghz->txrx);

    const bool honda = decoder && !strcmp(decoder->protocol->name, "Honda Rollback");
    const bool sequence =
        honda && (subghz->honda_review.sequence ||
                  subghz_scene_transmitter_has_sequence(subghz_txrx_get_fff_data(subghz->txrx)));
    const bool busy = subghz->state_notifications == SubGhzNotificationStateTx;
    subghz_view_transmitter_set_replay_mode(subghz->subghz_transmitter, honda && !sequence, busy);
    subghz_view_transmitter_set_sequence_mode(subghz->subghz_transmitter, sequence, busy);
    if(sequence) {
        if(!subghz->honda_review.summary[0]) {
            subghz_scene_transmitter_rebuild_sequence_summary(
                subghz, subghz_txrx_get_fff_data(subghz->txrx));
        }
        subghz_view_transmitter_set_sequence_commands(
            subghz->subghz_transmitter,
            subghz->honda_review.commands,
            subghz->honda_review.command_count);
    }
    if(decoder) {
        FuriString* key_str = furi_string_alloc();
        FuriString* frequency_str = furi_string_alloc();
        FuriString* modulation_str = furi_string_alloc();

        if(subghz_protocol_decoder_base_deserialize(
               decoder, subghz_txrx_get_fff_data(subghz->txrx)) == SubGhzProtocolStatusOk) {
            subghz_protocol_decoder_base_get_string(decoder, key_str);
            subghz_scene_transmitter_configure_button_map(subghz_txrx_get_fff_data(subghz->txrx));

            subghz_txrx_get_frequency_and_modulation(
                subghz->txrx, frequency_str, modulation_str, false);
            const char* text = furi_string_get_cstr(key_str);
            if(sequence && subghz->honda_review.summary[0]) text = subghz->honda_review.summary;
            subghz_view_transmitter_add_data_to_show(
                subghz->subghz_transmitter,
                text,
                furi_string_get_cstr(frequency_str),
                furi_string_get_cstr(modulation_str),
                subghz_txrx_protocol_is_transmittable(subghz->txrx, false));

            ret = true;
        }
        furi_string_free(frequency_str);
        furi_string_free(modulation_str);
        furi_string_free(key_str);
    }
    subghz_view_transmitter_set_radio_device_type(
        subghz->subghz_transmitter, subghz_txrx_radio_device_get(subghz->txrx));
    return ret;
}

void subghz_scene_transmitter_on_enter(void* context) {
    SubGhz* subghz = context;
    subghz_ensure_transmitter(subghz);

    subghz_custom_btns_reset();
    subghz->state_notifications = SubGhzNotificationStateIDLE;

    if(!subghz_scene_transmitter_update_data_show(subghz)) {
        view_dispatcher_send_custom_event(
            subghz->view_dispatcher, SubGhzCustomEventViewTransmitterError);
    }

    subghz_view_transmitter_set_callback(
        subghz->subghz_transmitter, subghz_scene_transmitter_callback, subghz);

    subghz->state_notifications = SubGhzNotificationStateIDLE;
    view_dispatcher_switch_to_view(subghz->view_dispatcher, SubGhzViewIdTransmitter);
}

bool subghz_scene_transmitter_on_event(void* context, SceneManagerEvent event) {
    // key concept: we start endless TX until user release OK button, and after this we send last
    // protocols repeats - this guarantee that one press OK will
    // be guarantee send the required minimum protocol data packets
    // for all of this we use subghz_block_generic_global.endless_tx in protocols _yield function.
    SubGhz* subghz = context;
    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == SubGhzCustomEventViewTransmitterSendStart) {
            SubGhzProtocolDecoderBase* decoder = subghz_txrx_get_decoder(subghz->txrx);
            const bool honda = decoder && !strcmp(decoder->protocol->name, "Honda Rollback");
            if(honda && subghz->state_notifications == SubGhzNotificationStateTx) return true;
            // user press OK - start endless TX
            subghz->state_notifications = SubGhzNotificationStateIDLE;
            subghz_block_generic_global.endless_tx = true;
            FlipperFormat* ff = subghz_txrx_get_fff_data(subghz->txrx);
            const bool sequence = honda && (subghz->honda_review.sequence ||
                                            subghz_scene_transmitter_has_sequence(ff));
            if(!subghz_block_generic_global.hitag2_replay_only &&
               (fiat_v1_flipper_needs_hitag2_key(ff) || renault_v1_flipper_needs_hitag2_key(ff))) {
                subghz_block_generic_global.endless_tx = false;
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneFiatV1Key);
                return true;
            }
            if(!subghz_block_generic_global.hitag2_replay_only &&
               ford_v1_jlr_flipper_needs_key(ff)) {
                subghz_block_generic_global.endless_tx = false;
                scene_manager_next_scene(subghz->scene_manager, SubGhzSceneJlrKey);
                return true;
            }
            if(!subghz_block_generic_global.hitag2_replay_only) {
                subghz_scene_transmitter_apply_selected_button(ff);
            }
            if(honda) {
                subghz_block_generic_global.endless_tx = false;
                if(!sequence) {
                    uint32_t count =
                        subghz_view_transmitter_get_press_count(subghz->subghz_transmitter);
                    flipper_format_rewind(ff);
                    flipper_format_insert_or_update_uint32(ff, "Press_Count", &count, 1);
                }
            }
            if(subghz_tx_start(subghz, ff)) {
                subghz->state_notifications = SubGhzNotificationStateTx;
                dolphin_deed(DolphinDeedSubGhzSend);
            } else {
                subghz_block_generic_global.endless_tx = false;
                subghz_scene_transmitter_restore_original_button(ff);
                subghz_scene_transmitter_update_data_show(subghz);
            }
            if(honda && !sequence) {
                flipper_format_rewind(ff);
                flipper_format_delete_key(ff, "Press_Count");
            }
            //redraw either way - TX start is also where a lost module is noticed
            subghz_scene_transmitter_update_data_show(subghz);
            return true;
        } else if(
            event.event == SubGhzCustomEventSceneFiatV1KeyTxStart ||
            event.event == SubGhzCustomEventSceneJlrKeyTxStart) {
            view_dispatcher_send_custom_event(
                subghz->view_dispatcher, SubGhzCustomEventViewTransmitterSendStart);
            return true;
        } else if(event.event == SubGhzCustomEventViewTransmitterSendStop) {
            // user release OK
            // we switch off endless_tx - that mean protocols yield finish endless transmission,
            // send upload "repeat=xx" times, and after will be stoped by tick event down this code.
            subghz_block_generic_global.endless_tx = false;
            return true;
        } else if(event.event == SubGhzCustomEventViewTransmitterSave) {
            subghz->honda_review.save_sequence = true;
            subghz->state_notifications = SubGhzNotificationStateIDLE;
            subghz_block_generic_global.endless_tx = false;
            subghz_txrx_stop(subghz->txrx);
            subghz_file_name_clear(subghz);
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneSaveName);
            return true;
        } else if(event.event == SubGhzCustomEventViewTransmitterBack) {
            scene_manager_search_and_switch_to_previous_scene(
                subghz->scene_manager, SubGhzSceneStart);
            return true;
        } else if(event.event == SubGhzCustomEventViewTransmitterError) {
            furi_string_set(subghz->error_str, "Protocol not\nfound!");
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneShowErrorSub);
        }
    } else if(event.type == SceneManagerEventTypeTick) {
        if(subghz->state_notifications == SubGhzNotificationStateTx) {
            // if hardware TX still working at this time so we just blink led and return
            if(!subghz_devices_is_async_complete_tx(subghz->txrx->radio_device)) {
                notification_message(subghz->notifications, &sequence_blink_magenta_10);
                return true;
                // if hardware TX was stoped so we stop TX correctly
            } else {
                subghz->state_notifications = SubGhzNotificationStateIDLE;
                subghz_txrx_stop(subghz->txrx);
                const bool have_button_map = subghz_custom_btn_map_is_available();
                subghz_scene_transmitter_restore_original_button(
                    subghz_txrx_get_fff_data(subghz->txrx));
                if(!have_button_map && subghz_custom_btn_get() != SUBGHZ_CUSTOM_BTN_OK) {
                    subghz_custom_btn_set(SUBGHZ_CUSTOM_BTN_OK);
                    int32_t tmp_counter = furi_hal_subghz_get_rolling_counter_mult();
                    furi_hal_subghz_set_rolling_counter_mult(0);
                    // Calling restore!
                    subghz_tx_start(subghz, subghz_txrx_get_fff_data(subghz->txrx));
                    subghz_txrx_stop(subghz->txrx);
                    // Calling restore 2nd time special for FAAC SLH!
                    // TODO: Find better way to restore after custom button is used!!!
                    subghz_tx_start(subghz, subghz_txrx_get_fff_data(subghz->txrx));
                    subghz_txrx_stop(subghz->txrx);
                    furi_hal_subghz_set_rolling_counter_mult(tmp_counter);
                }
                subghz_scene_transmitter_update_data_show(subghz);
            }
        }
        return true;
    }
    return false;
}

void subghz_scene_transmitter_on_exit(void* context) {
    SubGhz* subghz = context;
    subghz_view_transmitter_set_replay_mode(subghz->subghz_transmitter, false, false);
    subghz_view_transmitter_set_sequence_mode(subghz->subghz_transmitter, false, false);
    subghz->honda_review.sequence = false;
    subghz->honda_review.summary[0] = '\0';
    subghz->state_notifications = SubGhzNotificationStateIDLE;
    subghz_block_generic_global.hitag2_replay_only = false;
    subghz_block_generic_global.endless_tx = false;
    subghz_txrx_stop(subghz->txrx);

    subghz_txrx_reset_dynamic_and_custom_btns(subghz->txrx);
}
