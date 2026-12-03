#include <flipper_application/api_hashtable/api_hashtable.h>
#include <flipper_application/api_hashtable/compilesort.hpp>

#include <nfc/helpers/iso14443_4_layer.h>
#include <nfc/helpers/nxp_native_command.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_listener.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_poller.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_poller_i.h>

/*
 * ISO14443-4A symbols for MIFARE Plus/DESFire, NTAG4xx, Type 4 Tag and EMV.
 * The app no longer links this protocol, so its children (and parsers for
 * them) resolve these from this plugin, which the loader always loads first.
 */
static constexpr auto iso14443_4a_plugin_api_table = sort(create_array_t<sym_entry>(
    API_METHOD(iso14443_4_layer_alloc, Iso14443_4Layer*, (void)),
    API_METHOD(iso14443_4_layer_free, void, (Iso14443_4Layer * instance)),
    API_METHOD(iso14443_4_layer_reset, void, (Iso14443_4Layer * instance)),
    API_METHOD(iso14443_4a_alloc, Iso14443_4aData*, (void)),
    API_METHOD(iso14443_4a_copy, void, (Iso14443_4aData * data, const Iso14443_4aData* other)),
    API_METHOD(iso14443_4a_free, void, (Iso14443_4aData * data)),
    API_METHOD(iso14443_4a_get_base_data, Iso14443_3aData*, (const Iso14443_4aData* data)),
    API_METHOD(iso14443_4a_get_frame_size_max, uint16_t, (const Iso14443_4aData* data)),
    API_METHOD(iso14443_4a_get_fwt_fc_max, uint32_t, (const Iso14443_4aData* data)),
    API_METHOD(
        iso14443_4a_get_historical_bytes,
        const uint8_t*,
        (const Iso14443_4aData* data, uint32_t* count)),
    API_METHOD(iso14443_4a_get_uid, const uint8_t*, (const Iso14443_4aData* data, size_t* uid_len)),
    API_METHOD(
        iso14443_4a_is_equal,
        bool,
        (const Iso14443_4aData* data, const Iso14443_4aData* other)),
    API_METHOD(
        iso14443_4a_listener_send_block,
        Iso14443_4aError,
        (Iso14443_4aListener * instance, const BitBuffer* tx_buffer)),
    API_METHOD(
        iso14443_4a_load,
        bool,
        (Iso14443_4aData * data, FlipperFormat* ff, uint32_t version)),
    API_METHOD(iso14443_4a_poller_get_data, const Iso14443_4aData*, (Iso14443_4aPoller * instance)),
    API_METHOD(iso14443_4a_poller_halt, Iso14443_4aError, (Iso14443_4aPoller * instance)),
    API_METHOD(
        iso14443_4a_poller_send_block,
        Iso14443_4aError,
        (Iso14443_4aPoller * instance, const BitBuffer* tx_buffer, BitBuffer* rx_buffer)),
    API_METHOD(
        iso14443_4a_poller_send_block_pwt_ext,
        Iso14443_4aError,
        (Iso14443_4aPoller * instance, const BitBuffer* tx_buffer, BitBuffer* rx_buffer)),
    API_METHOD(iso14443_4a_reset, void, (Iso14443_4aData * data)),
    API_METHOD(iso14443_4a_save, bool, (const Iso14443_4aData* data, FlipperFormat* ff)),
    API_METHOD(
        iso14443_4a_set_uid,
        bool,
        (Iso14443_4aData * data, const uint8_t* uid, size_t uid_len)),
    API_METHOD(
        iso14443_4a_supports_bit_rate,
        bool,
        (const Iso14443_4aData* data, Iso14443_4aBitRate bit_rate)),
    API_METHOD(
        iso14443_4a_supports_frame_option,
        bool,
        (const Iso14443_4aData* data, Iso14443_4aFrameOption option)),
    API_METHOD(
        nxp_native_command_iso14443_4a_poller,
        Iso14443_4aError,
        (Iso14443_4aPoller * iso14443_4a_poller,
         NxpNativeCommandStatus* status_code,
         const BitBuffer* input_buffer,
         BitBuffer* result_buffer,
         NxpNativeCommandMode command_mode,
         BitBuffer* tx_buffer,
         BitBuffer* rx_buffer))));
