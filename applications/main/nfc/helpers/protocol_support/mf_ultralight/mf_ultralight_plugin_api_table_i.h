#include <flipper_application/api_hashtable/api_hashtable.h>
#include <flipper_application/api_hashtable/compilesort.hpp>

#include <nfc/protocols/mf_ultralight/mf_ultralight.h>

/*
 * Symbols this plugin publishes for card parsers that read mf_ultralight cards.
 * They live here rather than in the app's table because exporting them
 * from the app would link the protocol's implementation into the app.
 */
static constexpr auto mf_ultralight_plugin_api_table = sort(create_array_t<sym_entry>(
    API_METHOD(mf_ultralight_get_pages_total, uint16_t, (MfUltralightType type))));
