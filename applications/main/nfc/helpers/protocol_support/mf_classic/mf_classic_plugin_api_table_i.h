#include <flipper_application/api_hashtable/api_hashtable.h>
#include <flipper_application/api_hashtable/compilesort.hpp>

#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_sync.h>

/*
 * Symbols this plugin publishes for card parsers that read mf_classic cards.
 * They live here rather than in the app's table because exporting them
 * from the app would link the protocol's implementation into the app.
 */
#ifdef NFC_PROTOCOL_SUPPORT_EMULATE_ONLY
/*
 * The emulate build has no poller. A parser imports the sync reads as well as
 * the data accessors, so the reads resolve to a stub that reports no card: the
 * parser still loads and parses a saved card, and only reading through it,
 * which needs the read build, fails.
 */
static MfClassicError mf_classic_poller_absent(void) {
    return MfClassicErrorNotPresent;
}
#define MF_CLASSIC_POLLER_SYNC(x, ret_type, args_type)                                         \
    sym_entry {                                                                                \
        .hash = elf_gnu_hash(#x),                                                              \
        .address = (uint32_t)(static_cast<MfClassicError (*)(void)>(mf_classic_poller_absent)) \
    }
#else
#define MF_CLASSIC_POLLER_SYNC API_METHOD
#endif

static constexpr auto mf_classic_plugin_api_table = sort(create_array_t<sym_entry>(
    API_METHOD(mf_classic_alloc, MfClassicData*, (void)),
    API_METHOD(
        mf_classic_block_to_value,
        bool,
        (const MfClassicBlock* block, int32_t* value, uint8_t* addr)),
    API_METHOD(mf_classic_free, void, (MfClassicData * data)),
    API_METHOD(mf_classic_get_first_block_num_of_sector, uint8_t, (uint8_t sector)),
    API_METHOD(mf_classic_get_sector_by_block, uint8_t, (uint8_t block)),
    API_METHOD(
        mf_classic_get_sector_trailer_by_sector,
        MfClassicSectorTrailer*,
        (const MfClassicData* data, uint8_t sector_num)),
    API_METHOD(mf_classic_get_sector_trailer_num_by_block, uint8_t, (uint8_t block)),
    API_METHOD(mf_classic_get_sector_trailer_num_by_sector, uint8_t, (uint8_t sector)),
    API_METHOD(mf_classic_get_total_block_num, uint16_t, (MfClassicType type)),
    API_METHOD(mf_classic_get_total_sectors_num, uint8_t, (MfClassicType type)),
    API_METHOD(mf_classic_get_uid, const uint8_t*, (const MfClassicData* data, size_t* uid_len)),
    API_METHOD(mf_classic_is_block_read, bool, (const MfClassicData* data, uint8_t block_num)),
    API_METHOD(mf_classic_is_card_read, bool, (const MfClassicData* data)),
    API_METHOD(
        mf_classic_is_key_found,
        bool,
        (const MfClassicData* data, uint8_t sector_num, MfClassicKeyType key_type)),
    API_METHOD(mf_classic_is_sector_read, bool, (const MfClassicData* data, uint8_t sector_num)),
    MF_CLASSIC_POLLER_SYNC(
        mf_classic_poller_sync_auth,
        MfClassicError,
        (Nfc * nfc,
         uint8_t block_num,
         MfClassicKey* key,
         MfClassicKeyType key_type,
         MfClassicAuthContext* data)),
    MF_CLASSIC_POLLER_SYNC(
        mf_classic_poller_sync_detect_type,
        MfClassicError,
        (Nfc * nfc, MfClassicType* type)),
    MF_CLASSIC_POLLER_SYNC(
        mf_classic_poller_sync_read,
        MfClassicError,
        (Nfc * nfc, const MfClassicDeviceKeys* keys, MfClassicData* data)),
    MF_CLASSIC_POLLER_SYNC(
        mf_classic_poller_sync_read_block,
        MfClassicError,
        (Nfc * nfc,
         uint8_t block_num,
         MfClassicKey* key,
         MfClassicKeyType key_type,
         MfClassicBlock* data))));
