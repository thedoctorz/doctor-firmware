#include <flipper_application/api_hashtable/api_hashtable.h>
#include <flipper_application/api_hashtable/compilesort.hpp>

#include <nfc/protocols/iso15693_3/iso15693_3.h>
#include <nfc/protocols/iso15693_3/iso15693_3_i.h>
#include <nfc/protocols/iso15693_3/iso15693_3_listener_i.h>
#include <nfc/protocols/iso15693_3/iso15693_3_poller.h>

/*
 * ISO15693-3 symbols for SLIX.
 * The app no longer links this protocol, so its children (and parsers for
 * them) resolve these from this plugin, which the loader always loads first.
 */
static constexpr auto iso15693_3_plugin_api_table = sort(create_array_t<sym_entry>(
    API_METHOD(iso15693_3_alloc, Iso15693_3Data*, (void)),
    API_METHOD(iso15693_3_append_uid, void, (const Iso15693_3Data* data, BitBuffer* buf)),
    API_METHOD(iso15693_3_copy, void, (Iso15693_3Data * data, const Iso15693_3Data* other)),
    API_METHOD(
        iso15693_3_error_response_parse,
        bool,
        (Iso15693_3Error * error, const BitBuffer* buf)),
    API_METHOD(iso15693_3_free, void, (Iso15693_3Data * data)),
    API_METHOD(iso15693_3_get_block_count, uint16_t, (const Iso15693_3Data* data)),
    API_METHOD(
        iso15693_3_get_block_data,
        const uint8_t*,
        (const Iso15693_3Data* data, uint8_t block_index)),
    API_METHOD(iso15693_3_get_block_size, uint8_t, (const Iso15693_3Data* data)),
    API_METHOD(iso15693_3_get_manufacturer_id, uint8_t, (const Iso15693_3Data* data)),
    API_METHOD(iso15693_3_get_uid, const uint8_t*, (const Iso15693_3Data* data, size_t* uid_len)),
    API_METHOD(iso15693_3_is_block_locked, bool, (const Iso15693_3Data* data, uint8_t block_index)),
    API_METHOD(iso15693_3_is_equal, bool, (const Iso15693_3Data* data, const Iso15693_3Data* other)),
    API_METHOD(iso15693_3_is_equal_uid, bool, (const Iso15693_3Data* data, const uint8_t* uid)),
    API_METHOD(
        iso15693_3_listener_send_frame,
        Iso15693_3Error,
        (Iso15693_3Listener * instance, const BitBuffer* tx_buffer)),
    API_METHOD(
        iso15693_3_listener_set_extension_handler_table,
        Iso15693_3Error,
        (Iso15693_3Listener * instance,
         const Iso15693_3ExtensionHandlerTable* table,
         void* context)),
    API_METHOD(iso15693_3_load, bool, (Iso15693_3Data * data, FlipperFormat* ff, uint32_t version)),
    API_METHOD(iso15693_3_poller_get_data, const Iso15693_3Data*, (Iso15693_3Poller * instance)),
    API_METHOD(
        iso15693_3_poller_send_frame,
        Iso15693_3Error,
        (Iso15693_3Poller * instance,
         const BitBuffer* tx_buffer,
         BitBuffer* rx_buffer,
         uint32_t fwt)),
    API_METHOD(
        iso15693_3_poller_write_block,
        Iso15693_3Error,
        (Iso15693_3Poller * instance,
         const uint8_t* data,
         uint8_t block_number,
         uint8_t block_size)),
    API_METHOD(iso15693_3_reset, void, (Iso15693_3Data * data)),
    API_METHOD(iso15693_3_save, bool, (const Iso15693_3Data* data, FlipperFormat* ff)),
    API_METHOD(
        iso15693_3_set_block_data,
        void,
        (Iso15693_3Data * data,
         uint8_t block_num,
         const uint8_t* block_data,
         size_t block_data_size)),
    API_METHOD(
        iso15693_3_set_uid,
        bool,
        (Iso15693_3Data * data, const uint8_t* uid, size_t uid_len))));
