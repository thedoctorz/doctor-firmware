#include "../nfc_app_i.h"
#include "../nfc_app_icons.h"
#include "../helpers/protocol_support/nfc_protocol_support_gui_common.h"
#include "../helpers/protocol_support/nfc_protocol_support_unlock_helper.h"
#include <nfc/helpers/felica_crc.h>
#include <nfc/helpers/iso14443_crc.h>
#include <nfc/helpers/nfc_util.h>
#include <nfc/nfc.h>
#include <nfc/nfc_device.h>
#include <nfc/nfc_listener.h>
#include <nfc/nfc_poller.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_listener.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller_i.h>
#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_sync.h>
#include <nfc/protocols/mf_desfire/mf_desfire.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight.h>

static constexpr auto nfc_app_api_table = sort(create_array_t<sym_entry>(
    API_VARIABLE(I_ArrowC_1_36x36, const Icon),
    API_VARIABLE(I_Keychain_39x36, const Icon),
    API_VARIABLE(I_MFKey_qr_25x25, const Icon),
    API_VARIABLE(I_Modern_reader_18x34, const Icon),
    API_VARIABLE(I_Move_flipper_26x39, const Icon),
    API_VARIABLE(I_NFC_dolphin_emulation_51x64, const Icon),
    API_VARIABLE(I_NFC_manual_60x50, const Icon),
    API_VARIABLE(I_Nfc_10px, const Icon),
    API_VARIABLE(I_Release_arrow_18x15, const Icon),
    API_VARIABLE(I_check_big_20x17, const Icon),
    API_METHOD(
        nfc_append_filename_string_when_present,
        void,
        (NfcApp * instance, FuriString* string)),
    API_METHOD(nfc_protocol_support_common_submenu_callback, void, (void* context, uint32_t index)),
    API_METHOD(
        nfc_protocol_support_common_widget_callback,
        void,
        (GuiButtonType result, InputType type, void* context)),
    API_METHOD(nfc_protocol_support_common_on_enter_empty, void, (NfcApp * instance)),
    API_METHOD(
        nfc_protocol_support_common_on_event_empty,
        bool,
        (NfcApp * instance, SceneManagerEvent event)),
    API_METHOD(nfc_unlock_helper_setup_from_state, void, (NfcApp * instance)),
    API_METHOD(nfc_unlock_helper_card_detected_handler, void, (NfcApp * instance)),
    API_METHOD(felica_crc_append, void, (BitBuffer * buf)),
    API_METHOD(felica_crc_check, bool, (const BitBuffer* buf)),
    API_METHOD(felica_crc_trim, void, (BitBuffer * buf)),
    API_METHOD(iso14443_3a_alloc, Iso14443_3aData*, (void)),
    API_METHOD(iso14443_3a_copy, void, (Iso14443_3aData * data, const Iso14443_3aData* other)),
    API_METHOD(iso14443_3a_free, void, (Iso14443_3aData * data)),
    API_METHOD(iso14443_3a_get_cuid, uint32_t, (const Iso14443_3aData* data)),
    API_METHOD(iso14443_3a_get_uid, const uint8_t*, (const Iso14443_3aData* data, size_t* uid_len)),
    API_METHOD(
        iso14443_3a_is_equal,
        bool,
        (const Iso14443_3aData* data, const Iso14443_3aData* other)),
    API_METHOD(
        iso14443_3a_listener_send_standard_frame,
        Iso14443_3aError,
        (Iso14443_3aListener * instance, const BitBuffer* tx_buffer)),
    API_METHOD(
        iso14443_3a_listener_tx,
        Iso14443_3aError,
        (Iso14443_3aListener * instance, const BitBuffer* tx_buffer)),
    API_METHOD(
        iso14443_3a_listener_tx_with_custom_parity,
        Iso14443_3aError,
        (Iso14443_3aListener * instance, const BitBuffer* tx_buffer)),
    API_METHOD(
        iso14443_3a_load,
        bool,
        (Iso14443_3aData * data, FlipperFormat* ff, uint32_t version)),
    API_METHOD(
        iso14443_3a_poller_activate,
        Iso14443_3aError,
        (Iso14443_3aPoller * instance, Iso14443_3aData* iso14443_3a_data)),
    API_METHOD(iso14443_3a_poller_get_data, const Iso14443_3aData*, (Iso14443_3aPoller * instance)),
    API_METHOD(iso14443_3a_poller_halt, Iso14443_3aError, (Iso14443_3aPoller * instance)),
    API_METHOD(
        iso14443_3a_poller_send_standard_frame,
        Iso14443_3aError,
        (Iso14443_3aPoller * instance,
         const BitBuffer* tx_buffer,
         BitBuffer* rx_buffer,
         uint32_t fwt)),
    API_METHOD(
        iso14443_3a_poller_txrx_custom_parity,
        Iso14443_3aError,
        (Iso14443_3aPoller * instance,
         const BitBuffer* tx_buffer,
         BitBuffer* rx_buffer,
         uint32_t fwt)),
    API_METHOD(iso14443_3a_reset, void, (Iso14443_3aData * data)),
    API_METHOD(iso14443_3a_save, bool, (const Iso14443_3aData* data, FlipperFormat* ff)),
    API_METHOD(
        iso14443_3a_set_uid,
        bool,
        (Iso14443_3aData * data, const uint8_t* uid, size_t uid_len)),
    API_METHOD(iso14443_3a_supports_iso14443_4, bool, (const Iso14443_3aData* data)),
    API_METHOD(iso14443_crc_append, void, (Iso14443CrcType type, BitBuffer* buf)),
    API_METHOD(iso14443_crc_check, bool, (Iso14443CrcType type, const BitBuffer* buf)),
    API_METHOD(iso14443_crc_trim, void, (BitBuffer * buf)),
    API_METHOD(nfc_config, void, (Nfc * instance, NfcMode mode, NfcTech tech)),
    API_METHOD(nfc_device_alloc, NfcDevice*, (void)),
    API_METHOD(
        nfc_device_copy_data,
        void,
        (const NfcDevice* instance, NfcProtocol protocol, NfcDeviceData* protocol_data)),
    API_METHOD(nfc_device_free, void, (NfcDevice * instance)),
    API_METHOD(
        nfc_device_get_data,
        const NfcDeviceData*,
        (const NfcDevice* instance, NfcProtocol protocol)),
    API_METHOD(
        nfc_device_get_name,
        const char*,
        (const NfcDevice* instance, NfcDeviceNameType name_type)),
    API_METHOD(nfc_device_get_protocol, NfcProtocol, (const NfcDevice* instance)),
    API_METHOD(nfc_device_get_uid, const uint8_t*, (const NfcDevice* instance, size_t* uid_len)),
    API_METHOD(
        nfc_device_set_data,
        void,
        (NfcDevice * instance, NfcProtocol protocol, const NfcDeviceData* protocol_data)),
    API_METHOD(
        nfc_felica_listener_set_sensf_res_data,
        NfcError,
        (Nfc * instance,
         const uint8_t* idm,
         const uint8_t idm_len,
         const uint8_t* pmm,
         const uint8_t pmm_len,
         const uint16_t sys_code)),
    API_METHOD(
        nfc_felica_listener_timer_anticol_start,
        void,
        (Nfc * instance, uint8_t target_time_slot)),
    API_METHOD(
        nfc_listener_alloc,
        NfcListener*,
        (Nfc * nfc, NfcProtocol protocol, const NfcDeviceData* data)),
    API_METHOD(
        nfc_listener_start,
        void,
        (NfcListener * instance, NfcGenericCallback callback, void* context)),
    API_METHOD(nfc_listener_tx, NfcError, (Nfc * instance, const BitBuffer* tx_buffer)),
    API_METHOD(nfc_poller_alloc, NfcPoller*, (Nfc * nfc, NfcProtocol protocol)),
    API_METHOD(nfc_poller_get_data, const NfcDeviceData*, (const NfcPoller* instance)),
    API_METHOD(
        nfc_poller_start,
        void,
        (NfcPoller * instance, NfcGenericCallback callback, void* context)),
    API_METHOD(
        nfc_poller_trx,
        NfcError,
        (Nfc * instance, const BitBuffer* tx_buffer, BitBuffer* rx_buffer, uint32_t fwt)),
    API_METHOD(nfc_texkom_poller_rx, NfcError, (Nfc * instance, BitBuffer* rx_buffer)),
    API_METHOD(nfc_set_fdt_listen_fc, void, (Nfc * instance, uint32_t fdt_listen_fc)),
    API_METHOD(nfc_set_fdt_poll_fc, void, (Nfc * instance, uint32_t fdt_poll_fc)),
    API_METHOD(nfc_set_fdt_poll_poll_us, void, (Nfc * instance, uint32_t fdt_poll_poll_us)),
    API_METHOD(nfc_set_guard_time_us, void, (Nfc * instance, uint32_t guard_time_us)),
    API_METHOD(nfc_util_even_parity32, uint8_t, (uint32_t data)),
    API_METHOD(nfc_util_even_parity8, uint8_t, (uint8_t data)),
    API_METHOD(nfc_util_odd_parity8, uint8_t, (uint8_t data)),
    API_METHOD(nfc_poller_free, void, (NfcPoller * instance)),
    API_METHOD(
        nfc_poller_start_ex,
        void,
        (NfcPoller * instance, NfcGenericCallbackEx callback, void* context)),
    API_METHOD(nfc_poller_stop, void, (NfcPoller * instance)),
    API_METHOD(nfc_listener_stop, void, (NfcListener * instance)),
    API_METHOD(nfc_listener_free, void, (NfcListener * instance)),
    API_METHOD(nfc_save_shadow_file, bool, (NfcApp * instance)),
    API_METHOD(nfc_blink_read_start, void, (NfcApp * nfc)),
    API_METHOD(nfc_blink_emulate_start, void, (NfcApp * nfc)),
    API_METHOD(nfc_blink_detect_start, void, (NfcApp * nfc)),
    API_METHOD(nfc_blink_stop, void, (NfcApp * nfc)),
    API_METHOD(nfc_show_loading_label_popup, void, (void* context, const char* text, bool show)),
    API_METHOD(nfc_set_loading_label_progress, void, (void* context, float progress)),
    API_METHOD(nfc_text_store_clear, void, (NfcApp * nfc)),
    API_METHOD(nfc_app_run_external, void, (NfcApp * nfc, const char* app_path)),
    API_METHOD(nfc_app_alloc_poller, bool, (NfcApp * instance, NfcProtocol protocol)),
    API_METHOD(nfc_app_stop_poller, void, (NfcApp * instance)),
    API_METHOD(
        nfc_app_alloc_listener,
        bool,
        (NfcApp * instance, NfcProtocol protocol, const NfcDeviceData* data)),
    API_METHOD(nfc_app_stop_listener, void, (NfcApp * instance)),
    API_METHOD(nfc_app_stop_timer, void, (NfcApp * instance)),
    API_METHOD(
        nfc_detected_protocols_set,
        void,
        (NfcDetectedProtocols * instance, const NfcProtocol* types, uint32_t count)),
    API_METHOD(dict_attack_reset, void, (DictAttack * instance)),
    API_METHOD(
        dict_attack_set_callback,
        void,
        (DictAttack * instance, DictAttackCallback callback, void* context)),
    API_METHOD(dict_attack_set_header, void, (DictAttack * instance, const char* header)),
    API_METHOD(dict_attack_set_card_state, void, (DictAttack * instance, bool detected)),
    API_METHOD(dict_attack_set_sectors_total, void, (DictAttack * instance, uint8_t sectors_total)),
    API_METHOD(dict_attack_set_sectors_read, void, (DictAttack * instance, uint8_t sectors_read)),
    API_METHOD(dict_attack_set_keys_found, void, (DictAttack * instance, uint8_t keys_found)),
    API_METHOD(dict_attack_set_current_sector, void, (DictAttack * instance, uint8_t curr_sec)),
    API_METHOD(
        dict_attack_set_total_dict_keys,
        void,
        (DictAttack * instance, size_t dict_keys_total)),
    API_METHOD(dict_attack_set_current_dict_key, void, (DictAttack * instance, size_t cur_key_num)),
    API_METHOD(dict_attack_set_key_attack, void, (DictAttack * instance, uint8_t sector)),
    API_METHOD(dict_attack_reset_key_attack, void, (DictAttack * instance)),
    API_METHOD(
        dict_attack_set_nested_phase,
        void,
        (DictAttack * instance, MfClassicNestedPhase nested_phase)),
    API_METHOD(
        dict_attack_set_prng_type,
        void,
        (DictAttack * instance, MfClassicPrngType prng_type)),
    API_METHOD(dict_attack_set_backdoor, void, (DictAttack * instance, MfClassicBackdoor backdoor)),
    API_METHOD(
        dict_attack_set_nested_target_key,
        void,
        (DictAttack * instance, uint16_t target_key)),
    API_METHOD(dict_attack_set_msb_count, void, (DictAttack * instance, uint16_t msb_count)),
    API_METHOD(dict_attack_set_type, void, (DictAttack * instance, DictAttackType type)),
    API_METHOD(dict_attack_set_pages_total, void, (DictAttack * instance, uint8_t pages_total)),
    API_METHOD(dict_attack_set_pages_read, void, (DictAttack * instance, uint8_t pages_read)),
    API_METHOD(dict_attack_set_key_found, void, (DictAttack * instance, bool key_found)),
    API_METHOD(detect_reader_reset, void, (DetectReader * detect_reader)),
    API_METHOD(
        detect_reader_set_callback,
        void,
        (DetectReader * detect_reader, DetectReaderDoneCallback callback, void* context)),
    API_METHOD(
        detect_reader_set_nonces_max,
        void,
        (DetectReader * detect_reader, uint16_t nonces_max)),
    API_METHOD(
        detect_reader_set_nonces_collected,
        void,
        (DetectReader * detect_reader, uint16_t nonces_collected)),
    API_METHOD(
        detect_reader_set_state,
        void,
        (DetectReader * detect_reader, DetectReaderState state)),
    API_METHOD(
        detect_reader_set_uid,
        void,
        (DetectReader * detect_reader, uint8_t* uid, uint8_t uid_len))));
