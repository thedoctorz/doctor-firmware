#pragma once

#include "helpers/subghz_types.h"
#include "helpers/subghz_gen_info.h"
#include <lib/subghz/types.h>
#include "subghz.h"
#include "views/receiver.h"
#include "views/transmitter.h"
#include "views/honda_seq.h"
#include "views/subghz_read_raw.h"

#include <gui/gui.h>
#include <assets_icons.h>
#include <dialogs/dialogs.h>
#include <gui/scene_manager.h>
#include <notification/notification_messages.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <gui/modules/popup.h>
#include <gui/modules/text_input.h>
#include <gui/modules/byte_input.h>
#include <gui/modules/number_input.h>
#include <gui/modules/widget.h>

#include <subghz/scenes/subghz_scene.h>
#include <lib/subghz/subghz_worker.h>
#include <lib/subghz/subghz_raw_file_reader.h>
#include <lib/subghz/subghz_setting.h>
#include <lib/subghz/receiver.h>
#include <lib/subghz/transmitter.h>

#include "subghz_history.h"
#include "subghz_last_settings.h"

#include <gui/modules/variable_item_list.h>
#include <lib/toolbox/path.h>

#include "rpc/rpc_app.h"

#include "helpers/subghz_threshold_rssi.h"

#include "helpers/subghz_txrx.h"
#include "helpers/subghz_frequency_analyzer_plugin.h"
#include "helpers/subghz_scene_plugin.h"

#include <flipper_application/plugins/composite_resolver.h>
#include <flipper_application/plugins/plugin_manager.h>

#include "helpers/subghz_gps.h"

#define SUBGHZ_MAX_LEN_NAME      64
#define SUBGHZ_EXT_PRESET_NAME   true
#define SUBGHZ_RAW_THRESHOLD_MIN (-90.0f)
#define SUBGHZ_MEASURE_LOADING   false

struct SubGhz {
    Gui* gui;
    NotificationApp* notifications;

    SubGhzTxRx* txrx;

    SceneManager* scene_manager;
    ViewDispatcher* view_dispatcher;

    Submenu* submenu;
    Popup* popup;
    TextInput* text_input;
    ByteInput* byte_input;
    NumberInput* number_input;
    Widget* widget;
    DialogsApp* dialogs;
    FuriString* file_path;
    FuriString* file_path_tmp;
    char file_name_tmp[SUBGHZ_MAX_LEN_NAME];
    SubGhzNotificationState state_notifications;

    SubGhzViewReceiver* subghz_receiver;
    SubGhzViewTransmitter* subghz_transmitter;
    SubGhzViewHondaSeq* subghz_honda_seq;
    VariableItemList* variable_item_list;
    VariableItemList* protocol_list;

    SubGhzReadRAW* subghz_read_raw;
    void* raw_rx_tx;
    bool raw_send_only;
    bool raw_auto_locked;

    bool save_datetime_set;
    DateTime save_datetime;

    SubGhzLastSettings* last_settings;

    SubGhzProtocolFlag filter;
    SubGhzProtocolFlag ignore_filter;
    FuriString* error_str;
    SubGhzLock lock;

    GenInfo* gen_info;

    SubGhzRawFileReader* decode_raw_reader;

    SubGhzThresholdRssi* threshold_rssi;
    SubGhzRxKeyState rx_key_state;
    SubGhzHistory* history;

    CompositeApiResolver* api_resolver;
    uint8_t api_resolver_refs;
    PluginManager* freq_analyzer_plugin_manager;
    const SubGhzFrequencyAnalyzerPlugin* freq_analyzer_plugin;

    struct {
        uint16_t rows[5];
        uint8_t count;
        bool sequence;
        char summary[96];
        uint8_t commands[5];
        uint8_t command_count;
        bool save_sequence;
    } honda_review;
    uint16_t idx_menu_chosen;
    SubGhzLoadTypeFile load_type_file;
    uint8_t tx_power;
    void* rpc_ctx;

    SubGhzGps* gps;

    uint16_t settings_user_idx;
    uint8_t settings_user_static_index;
    uint8_t settings_user_hopper_index;
    char settings_user_text[16];

    uint8_t receiver_tune_debounce;
    bool receiver_tune_needs_preset_reload;
    bool receiver_settings_dirty;

    uint16_t rx_presented;
    uint8_t rx_list_owner;

    uint16_t rx_autosaved;

    bool ext_radio_announced;

    SubGhzScenePlugin add_manually_plugin;
    SubGhzScenePlugin clean_dupes_plugin;
    SubGhzScenePlugin settings_manager_plugin;
    SubGhzScenePlugin settings_plugin;
};

#ifdef __cplusplus
extern "C" {
#endif

void subghz_views_release_idle(SubGhz* subghz);
void subghz_ensure_transmitter(SubGhz* subghz);
void subghz_ensure_read_raw(SubGhz* subghz);
void subghz_ensure_byte_input(SubGhz* subghz);
void subghz_ensure_number_input(SubGhz* subghz);
void subghz_ensure_text_input(SubGhz* subghz);
void subghz_ensure_honda_seq(SubGhz* subghz);
void subghz_ensure_variable_item_list(SubGhz* subghz);
void subghz_ensure_protocol_list(SubGhz* subghz);
void subghz_blink_start(SubGhz* subghz);
void subghz_blink_stop(SubGhz* subghz);

void subghz_ext_radio_notice(SubGhz* subghz);

bool subghz_tx_start(SubGhz* subghz, FlipperFormat* flipper_format);
void subghz_dialog_message_freq_error(SubGhz* subghz, bool only_rx);
void subghz_dialog_message_no_ext_module(SubGhz* subghz);

bool subghz_key_load(SubGhz* subghz, const char* file_path, bool show_dialog);
bool subghz_get_next_name_file(SubGhz* subghz, uint8_t max_len);
bool subghz_save_protocol_to_file(
    SubGhz* subghz,
    FlipperFormat* flipper_format,
    const char* dev_file_name);
bool subghz_save_raw_from_key(SubGhz* subghz, const char* file_path);
void subghz_save_to_file(void* context);
bool subghz_load_protocol_from_file(SubGhz* subghz);
bool subghz_rename_file(SubGhz* subghz);
bool subghz_file_available(SubGhz* subghz);
bool subghz_delete_file(SubGhz* subghz);
void subghz_file_name_clear(SubGhz* subghz);
bool subghz_restore_raw_file_path(SubGhz* subghz);
bool subghz_path_is_file(FuriString* path);
SubGhzLoadTypeFile subghz_get_load_type_file(SubGhz* subghz);

FlipperFormat* subghz_get_current_signal_data(SubGhz* subghz);

bool subghz_current_signal_is_from_file(SubGhz* subghz);

void subghz_lock(SubGhz* subghz);
void subghz_unlock(SubGhz* subghz);
bool subghz_is_locked(SubGhz* subghz);

void subghz_rx_key_state_set(SubGhz* subghz, SubGhzRxKeyState state);
SubGhzRxKeyState subghz_rx_key_state_get(SubGhz* subghz);

extern const NotificationSequence subghz_sequence_rx;
extern const NotificationSequence subghz_sequence_rx_locked;

#ifdef __cplusplus
}
#endif
