#include <flipper_application/api_hashtable/api_hashtable.h>
#include <flipper_application/api_hashtable/compilesort.hpp>

#include <nfc/protocols/mf_desfire/mf_desfire.h>

/*
 * Symbols this plugin publishes for card parsers that read mf_desfire cards.
 * They live here rather than in the app's table because exporting them
 * from the app would link the protocol's implementation into the app.
 */
static constexpr auto mf_desfire_plugin_api_table = sort(create_array_t<sym_entry>(
    API_METHOD(
        mf_desfire_get_application,
        const MfDesfireApplication*,
        (const MfDesfireData* data, const MfDesfireApplicationId* app_id)),
    API_METHOD(
        mf_desfire_get_file_data,
        const MfDesfireFileData*,
        (const MfDesfireApplication* data, const MfDesfireFileId* file_id)),
    API_METHOD(
        mf_desfire_get_file_settings,
        const MfDesfireFileSettings*,
        (const MfDesfireApplication* data, const MfDesfireFileId* file_id))));
