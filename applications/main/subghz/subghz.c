/* Abandon hope, all ye who enter here. */

#include <furi/core/log.h>
#include <subghz/types.h>
#include <lib/toolbox/path.h>
#include <float_tools.h>
#include <stdint.h>
#include "subghz_i.h"

#define TAG "SubGhzApp"

bool subghz_custom_event_callback(void* context, uint32_t event) {
    furi_assert(context);
    SubGhz* subghz = context;
    return scene_manager_handle_custom_event(subghz->scene_manager, event);
}

bool subghz_back_event_callback(void* context) {
    furi_assert(context);
    SubGhz* subghz = context;
    return scene_manager_handle_back_event(subghz->scene_manager);
}

void subghz_ext_radio_notice(SubGhz* subghz) {
    furi_assert(subghz);
    if(subghz->ext_radio_announced) return;
    if(subghz_txrx_radio_device_get(subghz->txrx) != SubGhzRadioDeviceTypeExternalCC1101) return;
    subghz->ext_radio_announced = true;
    if(scene_manager_get_current_scene(subghz->scene_manager) == SubGhzSceneReceiver) return;
    scene_manager_next_scene(subghz->scene_manager, SubGhzSceneRadioConnected);
}

static void subghz_phone_gps_on_tick(SubGhz* subghz) {
    if(!subghz->gps || !subghz->last_settings || !subghz->last_settings->gps_companion) return;

    subghz_gps_rx_session_note_fix(subghz->gps);
    if(!subghz_gps_poll_companion_link(subghz->gps)) return;

    subghz_gps_companion_disconnected(subghz->gps);
    subghz->last_settings->gps_companion = false;
    subghz_last_settings_save(subghz->last_settings);

    if(scene_manager_get_current_scene(subghz->scene_manager) == SubGhzSceneReceiverConfig) {
        view_dispatcher_send_custom_event(
            subghz->view_dispatcher, SubGhzCustomEventSceneSettingReload);
    }
}

void subghz_tick_event_callback(void* context) {
    furi_assert(context);
    SubGhz* subghz = context;
    subghz_phone_gps_on_tick(subghz);
    scene_manager_handle_tick_event(subghz->scene_manager);
}

static void subghz_rpc_command_callback(const RpcAppSystemEvent* event, void* context) {
    furi_assert(context);
    SubGhz* subghz = context;

    furi_assert(subghz->rpc_ctx);

    if(event->type == RpcAppEventTypeSessionClose) {
        view_dispatcher_send_custom_event(
            subghz->view_dispatcher, SubGhzCustomEventSceneRpcSessionClose);
        rpc_system_app_set_callback(subghz->rpc_ctx, NULL, NULL);
        subghz->rpc_ctx = NULL;
    } else if(event->type == RpcAppEventTypeAppExit) {
        view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventSceneExit);
    } else if(event->type == RpcAppEventTypeLoadFile) {
        furi_assert(event->data.type == RpcAppSystemEventDataTypeString);
        furi_string_set(subghz->file_path, event->data.string);
        view_dispatcher_send_custom_event(subghz->view_dispatcher, SubGhzCustomEventSceneRpcLoad);
    } else if(event->type == RpcAppEventTypeButtonPress) {
        view_dispatcher_send_custom_event(
            subghz->view_dispatcher, SubGhzCustomEventSceneRpcButtonPress);
    } else if(event->type == RpcAppEventTypeButtonRelease) {
        view_dispatcher_send_custom_event(
            subghz->view_dispatcher, SubGhzCustomEventSceneRpcButtonRelease);
    } else if(event->type == RpcAppEventTypeButtonPressRelease) {
        view_dispatcher_send_custom_event(
            subghz->view_dispatcher, SubGhzCustomEventSceneRpcButtonPressRelease);
    } else {
        rpc_system_app_confirm(subghz->rpc_ctx, false);
    }
}
void subghz_views_release_idle(SubGhz* subghz) {
    if(subghz->subghz_transmitter) {
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdTransmitter);
        subghz_view_transmitter_free(subghz->subghz_transmitter);
        subghz->subghz_transmitter = NULL;
    }
    if(subghz->subghz_read_raw) {
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdReadRAW);
        subghz_read_raw_free(subghz->subghz_read_raw);
        subghz->subghz_read_raw = NULL;
    }
    if(subghz->byte_input) {
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdByteInput);
        byte_input_free(subghz->byte_input);
        subghz->byte_input = NULL;
    }
    if(subghz->number_input) {
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdNumberInput);
        number_input_free(subghz->number_input);
        subghz->number_input = NULL;
    }
    if(subghz->text_input) {
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdTextInput);
        text_input_free(subghz->text_input);
        subghz->text_input = NULL;
    }
    if(subghz->subghz_honda_seq) {
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdHondaSeq);
        subghz_view_honda_seq_free(subghz->subghz_honda_seq);
        subghz->subghz_honda_seq = NULL;
    }
    if(subghz->variable_item_list) {
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdVariableItemList);
        variable_item_list_free(subghz->variable_item_list);
        subghz->variable_item_list = NULL;
    }
    if(subghz->protocol_list) {
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdProtocolList);
        variable_item_list_free(subghz->protocol_list);
        subghz->protocol_list = NULL;
    }
}

void subghz_ensure_transmitter(SubGhz* subghz) {
    if(subghz->subghz_transmitter) return;
    subghz->subghz_transmitter = subghz_view_transmitter_alloc();
    view_dispatcher_add_view(
        subghz->view_dispatcher,
        SubGhzViewIdTransmitter,
        subghz_view_transmitter_get_view(subghz->subghz_transmitter));
}

void subghz_ensure_read_raw(SubGhz* subghz) {
    if(subghz->subghz_read_raw) return;
    subghz->subghz_read_raw = subghz_read_raw_alloc(!subghz->history);
    view_dispatcher_add_view(
        subghz->view_dispatcher,
        SubGhzViewIdReadRAW,
        subghz_read_raw_get_view(subghz->subghz_read_raw));
}

void subghz_ensure_byte_input(SubGhz* subghz) {
    if(subghz->byte_input) return;
    subghz->byte_input = byte_input_alloc();
    view_dispatcher_add_view(
        subghz->view_dispatcher, SubGhzViewIdByteInput, byte_input_get_view(subghz->byte_input));
}

void subghz_ensure_number_input(SubGhz* subghz) {
    if(subghz->number_input) return;
    subghz->number_input = number_input_alloc();
    view_dispatcher_add_view(
        subghz->view_dispatcher,
        SubGhzViewIdNumberInput,
        number_input_get_view(subghz->number_input));
}

void subghz_ensure_text_input(SubGhz* subghz) {
    if(subghz->text_input) return;
    subghz->text_input = text_input_alloc();
    view_dispatcher_add_view(
        subghz->view_dispatcher, SubGhzViewIdTextInput, text_input_get_view(subghz->text_input));
}

void subghz_ensure_honda_seq(SubGhz* subghz) {
    if(subghz->subghz_honda_seq) return;
    subghz->subghz_honda_seq = subghz_view_honda_seq_alloc();
    view_dispatcher_add_view(
        subghz->view_dispatcher,
        SubGhzViewIdHondaSeq,
        subghz_view_honda_seq_get_view(subghz->subghz_honda_seq));
}

void subghz_ensure_variable_item_list(SubGhz* subghz) {
    if(subghz->variable_item_list) return;
    subghz->variable_item_list = variable_item_list_alloc();
    view_dispatcher_add_view(
        subghz->view_dispatcher,
        SubGhzViewIdVariableItemList,
        variable_item_list_get_view(subghz->variable_item_list));
}

void subghz_ensure_protocol_list(SubGhz* subghz) {
    if(subghz->protocol_list) return;
    subghz->protocol_list = variable_item_list_alloc();
    view_dispatcher_add_view(
        subghz->view_dispatcher,
        SubGhzViewIdProtocolList,
        variable_item_list_get_view(subghz->protocol_list));
}

SubGhz* subghz_alloc(bool alloc_for_tx_only) {
    SubGhz* subghz = malloc(sizeof(SubGhz));
    subghz->raw_rx_tx = NULL;
    subghz->honda_review.count = 0;
    subghz->honda_review.sequence = false;
    subghz->honda_review.summary[0] = '\0';
    subghz->honda_review.command_count = 0;
    subghz->honda_review.save_sequence = false;

    subghz->file_path = furi_string_alloc();
    subghz->file_path_tmp = furi_string_alloc();
    subghz->receiver_tune_debounce = 0;
    subghz->receiver_tune_needs_preset_reload = false;
    subghz->receiver_settings_dirty = false;
    subghz->ext_radio_announced = false;

    // GUI
    subghz->gui = furi_record_open(RECORD_GUI);

    // View Dispatcher
    subghz->view_dispatcher = view_dispatcher_alloc();

    subghz->scene_manager = scene_manager_alloc(&subghz_scene_handlers, subghz);
    view_dispatcher_set_event_callback_context(subghz->view_dispatcher, subghz);
    view_dispatcher_set_custom_event_callback(
        subghz->view_dispatcher, subghz_custom_event_callback);
    view_dispatcher_set_navigation_event_callback(
        subghz->view_dispatcher, subghz_back_event_callback);
    view_dispatcher_set_tick_event_callback(
        subghz->view_dispatcher, subghz_tick_event_callback, 100);

    // Open Notification record
    subghz->notifications = furi_record_open(RECORD_NOTIFICATION);
#if SUBGHZ_MEASURE_LOADING
    uint32_t load_ticks = furi_get_tick();
#endif
    subghz->last_settings = subghz_last_settings_alloc();
    subghz_last_settings_load(subghz->last_settings, 0);
    furi_hal_subghz_set_ext_leds_and_amp(subghz->last_settings->leds_and_amp);
    subghz->txrx = subghz_txrx_alloc();

    if(!alloc_for_tx_only) {
        // SubMenu
        subghz->submenu = submenu_alloc();
        view_dispatcher_add_view(
            subghz->view_dispatcher, SubGhzViewIdMenu, submenu_get_view(subghz->submenu));

        // Receiver
        subghz->subghz_receiver = subghz_view_receiver_alloc();
        view_dispatcher_add_view(
            subghz->view_dispatcher,
            SubGhzViewIdReceiver,
            subghz_view_receiver_get_view(subghz->subghz_receiver));
    }
    // Popup
    subghz->popup = popup_alloc();
    view_dispatcher_add_view(
        subghz->view_dispatcher, SubGhzViewIdPopup, popup_get_view(subghz->popup));
    if(!alloc_for_tx_only) {
        // Custom Widget
        subghz->widget = widget_alloc();
        view_dispatcher_add_view(
            subghz->view_dispatcher, SubGhzViewIdWidget, widget_get_view(subghz->widget));
    }
    //Dialog
    subghz->dialogs = furi_record_open(RECORD_DIALOGS);

    //init threshold rssi
    subghz->threshold_rssi = subghz_threshold_rssi_alloc();

    //init TxRx & Protocol & History & KeyBoard
    subghz_unlock(subghz);

    SubGhzSetting* setting = subghz_txrx_get_setting(subghz->txrx);
    const size_t preset_count = subghz_setting_get_preset_count(setting);
    if(preset_count && subghz->last_settings->preset_index >= preset_count) {
        subghz->last_settings->preset_index = SUBGHZ_LAST_SETTING_DEFAULT_PRESET;
    }

    if(!alloc_for_tx_only) {
        subghz->tx_power = subghz->last_settings->tx_power;
        subghz->last_settings->frequency =
            subghz_txrx_frequency_make_valid(subghz->txrx, subghz->last_settings->frequency);
        subghz_txrx_set_preset_internal(
            subghz->txrx,
            subghz->last_settings->frequency,
            subghz->last_settings->preset_index,
            subghz->tx_power);
        subghz->history = subghz_history_alloc();
        subghz_txrx_set_history(subghz->txrx, subghz->history);
        subghz->gps = subghz_gps_alloc();
        subghz_gps_set_companion_enabled(subghz->gps, subghz->last_settings->gps_companion);
    } else {
        subghz->history = NULL;
        subghz->gps = NULL;
    }

    subghz_rx_key_state_set(subghz, SubGhzRxKeyStateIDLE);

    subghz->rx_presented = 0;
    subghz->rx_list_owner = 0;
    subghz->rx_autosaved = 0;

    subghz->gen_info = malloc(sizeof(GenInfo));

    if(!alloc_for_tx_only) {
        subghz->ignore_filter = subghz->last_settings->ignore_filter;
        subghz->filter = subghz->last_settings->filter;
        subghz->tx_power = subghz->last_settings->tx_power;
        subghz_txrx_set_disabled_protocols(
            subghz->txrx, furi_string_get_cstr(subghz->last_settings->disabled_protocols));
    } else {
        subghz->filter = SubGhzProtocolFlag_Decodable;
        subghz->ignore_filter = 0x0;
        subghz->tx_power = 0;
    }

    subghz_txrx_receiver_set_filter(subghz->txrx, subghz->filter);
    subghz_txrx_set_need_save_callback(subghz->txrx, subghz_save_to_file, subghz);

    if(!alloc_for_tx_only) {
        if(!float_is_equal(subghz->last_settings->rssi, 0)) {
            subghz_threshold_rssi_set(subghz->threshold_rssi, subghz->last_settings->rssi);
        } else {
            subghz->last_settings->rssi = SUBGHZ_LAST_SETTING_FREQUENCY_ANALYZER_TRIGGER;
        }
    }
#if SUBGHZ_MEASURE_LOADING
    load_ticks = furi_get_tick() - load_ticks;
    FURI_LOG_I(TAG, "Loaded: %ld ms.", load_ticks);
#endif
    //Init Error_str
    subghz->error_str = furi_string_alloc();

    return subghz;
}

void subghz_free(SubGhz* subghz, bool alloc_for_tx_only) {
    furi_assert(subghz);

    subghz_frequency_analyzer_plugin_unload(subghz);
    subghz_scene_plugin_release(subghz, &subghz->add_manually_plugin);
    subghz_scene_plugin_release(subghz, &subghz->clean_dupes_plugin);
    subghz_scene_plugin_release(subghz, &subghz->settings_manager_plugin);
    subghz_scene_plugin_release(subghz, &subghz->settings_plugin);

    if(subghz->rpc_ctx) {
        rpc_system_app_set_callback(subghz->rpc_ctx, NULL, NULL);
        rpc_system_app_send_exited(subghz->rpc_ctx);
        subghz_blink_stop(subghz);
        subghz->rpc_ctx = NULL;
    }

    if(subghz->raw_rx_tx) subghz_scene_raw_rx_tx_on_exit(subghz);

    subghz_txrx_speaker_off(subghz->txrx);
    subghz_txrx_stop(subghz->txrx);
    subghz_txrx_sleep(subghz->txrx);

    if(!alloc_for_tx_only) {
        // Receiver
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdReceiver);
        subghz_view_receiver_free(subghz->subghz_receiver);

        // Custom Widget
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdWidget);
        widget_free(subghz->widget);
    }
    //Dialog
    furi_record_close(RECORD_DIALOGS);

    subghz_views_release_idle(subghz);
    if(!alloc_for_tx_only) {
        // Submenu
        view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdMenu);
        submenu_free(subghz->submenu);
    }
    // Popup
    view_dispatcher_remove_view(subghz->view_dispatcher, SubGhzViewIdPopup);
    popup_free(subghz->popup);

    // Scene manager
    scene_manager_free(subghz->scene_manager);

    // View Dispatcher
    view_dispatcher_free(subghz->view_dispatcher);

    // GUI
    furi_record_close(RECORD_GUI);
    subghz->gui = NULL;

    // GPS: stop worker, release UART and restore the expansion service
    if(subghz->gps) {
        subghz_gps_free(subghz->gps);
        subghz->gps = NULL;
    }

    subghz_last_settings_free(subghz->last_settings);

    // threshold rssi
    subghz_threshold_rssi_free(subghz->threshold_rssi);

    if(!alloc_for_tx_only) {
        subghz_txrx_set_history(subghz->txrx, NULL);
        subghz_history_free(subghz->history);
    }

    free(subghz->gen_info);

    //TxRx
    subghz_txrx_free(subghz->txrx);

    //Error string
    furi_string_free(subghz->error_str);

    // Notifications
    furi_record_close(RECORD_NOTIFICATION);
    subghz->notifications = NULL;

    // Path strings
    furi_string_free(subghz->file_path);
    furi_string_free(subghz->file_path_tmp);

    // The rest
    free(subghz);
}

int32_t subghz_app(void* p) {
    const char* args = (const char*)p;
    bool start_analyzer = (args != NULL) && (strcmp(args, "analyzer") == 0);
    const bool start_dual_receiver = (args != NULL) && (strcmp(args, "dual_rx") == 0);

    uint32_t start_rx_frequency = 0;
    bool start_receiver = (args != NULL) && (sscanf(args, "rx %lu", &start_rx_frequency) == 1) &&
                          (start_rx_frequency > 0);

    uint32_t start_raw_frequency = 0;
    uint32_t start_raw_preset = UINT32_MAX;
    int raw_fields = 0;
    if(args != NULL) {
        unsigned long raw_freq = 0;
        unsigned long raw_preset = 0;
        raw_fields = sscanf(args, "readraw %lu %lu", &raw_freq, &raw_preset);
        if(raw_fields >= 1 && raw_freq > 0) {
            start_raw_frequency = (uint32_t)raw_freq;
            if(raw_fields >= 2) start_raw_preset = (uint32_t)raw_preset;
        }
    }
    const bool start_read_raw = start_raw_frequency > 0;

    bool alloc_for_tx;
    if(args && strlen(args) && !start_analyzer && !start_receiver && !start_read_raw &&
       !start_dual_receiver) {
        alloc_for_tx = true;
    } else {
        alloc_for_tx = false;
    }

    SubGhz* subghz = subghz_alloc(alloc_for_tx);

    if(alloc_for_tx) {
        subghz->raw_send_only = true;
    } else {
        subghz->raw_send_only = false;
    }

    // Check argument and run corresponding scene
    if(start_dual_receiver) {
        view_dispatcher_attach_to_gui(
            subghz->view_dispatcher, subghz->gui, ViewDispatcherTypeFullscreen);
        furi_string_set(subghz->file_path, SUBGHZ_APP_FOLDER);
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneStart);
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneReceiverDual);
    } else if(start_analyzer) {
        view_dispatcher_attach_to_gui(
            subghz->view_dispatcher, subghz->gui, ViewDispatcherTypeFullscreen);
        furi_string_set(subghz->file_path, SUBGHZ_APP_FOLDER);
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneStart);
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneFrequencyAnalyzer);
        subghz_ext_radio_notice(subghz);
    } else if(start_receiver) {
        view_dispatcher_attach_to_gui(
            subghz->view_dispatcher, subghz->gui, ViewDispatcherTypeFullscreen);
        furi_string_set(subghz->file_path, SUBGHZ_APP_FOLDER);
        subghz->last_settings->frequency = start_rx_frequency;
        subghz->last_settings->enable_hopping = false;
        subghz_txrx_set_preset_internal(
            subghz->txrx,
            start_rx_frequency,
            subghz->last_settings->preset_index,
            subghz->tx_power);
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneStart);
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneReceiver);
        subghz_ext_radio_notice(subghz);
    } else if(start_read_raw) {
        view_dispatcher_attach_to_gui(
            subghz->view_dispatcher, subghz->gui, ViewDispatcherTypeFullscreen);
        furi_string_set(subghz->file_path, SUBGHZ_APP_FOLDER);
        subghz->last_settings->frequency = start_raw_frequency;
        subghz->last_settings->enable_hopping = false;
        if(start_raw_preset != UINT32_MAX) {
            subghz->last_settings->preset_index = start_raw_preset;
        }
        subghz_txrx_set_preset_internal(
            subghz->txrx,
            start_raw_frequency,
            subghz->last_settings->preset_index,
            subghz->tx_power);
        subghz_rx_key_state_set(subghz, SubGhzRxKeyStateIDLE);
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneStart);
        scene_manager_next_scene(subghz->scene_manager, SubGhzSceneReadRAW);
        subghz_ext_radio_notice(subghz);
    } else if(p && strlen(p)) {
        uint32_t rpc_ctx = 0;

        if(sscanf(p, "RPC %lX", &rpc_ctx) == 1) {
            subghz->rpc_ctx = (void*)rpc_ctx;
            rpc_system_app_set_callback(subghz->rpc_ctx, subghz_rpc_command_callback, subghz);
            rpc_system_app_send_started(subghz->rpc_ctx);
            view_dispatcher_attach_to_gui(
                subghz->view_dispatcher, subghz->gui, ViewDispatcherTypeDesktop);
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneRpc);
        } else {
            view_dispatcher_attach_to_gui(
                subghz->view_dispatcher, subghz->gui, ViewDispatcherTypeFullscreen);
            if(subghz_key_load(subghz, p, true)) {
                furi_string_set(subghz->file_path, (const char*)p);

                if(subghz_get_load_type_file(subghz) == SubGhzLoadTypeFileRaw) {
                    //Load Raw TX
                    subghz_rx_key_state_set(subghz, SubGhzRxKeyStateRAWLoad);
                    scene_manager_next_scene(subghz->scene_manager, SubGhzSceneReadRAW);
                } else {
                    //Load transmitter TX
                    scene_manager_next_scene(subghz->scene_manager, SubGhzSceneTransmitter);
                }
                subghz_ext_radio_notice(subghz);
            } else {
                //exit app
                scene_manager_stop(subghz->scene_manager);
                view_dispatcher_stop(subghz->view_dispatcher);
            }
        }
    } else {
        view_dispatcher_attach_to_gui(
            subghz->view_dispatcher, subghz->gui, ViewDispatcherTypeFullscreen);
        furi_string_set(subghz->file_path, SUBGHZ_APP_FOLDER);
        if(subghz_txrx_is_database_loaded(subghz->txrx)) {
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneStart);
            subghz_ext_radio_notice(subghz);
        } else {
            scene_manager_set_scene_state(
                subghz->scene_manager, SubGhzSceneShowError, SubGhzCustomEventManagerSet);
            furi_string_set(
                subghz->error_str,
                "No SD card or\ndatabase found.\nSome app function\nmay be reduced.");
            scene_manager_next_scene(subghz->scene_manager, SubGhzSceneShowError);
        }
    }

    furi_hal_power_suppress_charge_enter();

    view_dispatcher_run(subghz->view_dispatcher);

    furi_hal_power_suppress_charge_exit();

    subghz_free(subghz, alloc_for_tx);

    return 0;
}
