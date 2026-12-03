#include <flipper_application/api_hashtable/api_hashtable.h>
#include <flipper_application/api_hashtable/compilesort.hpp>

#include "mf_ultralight_plugin_api_table_i.h"

static_assert(
    !has_hash_collisions(mf_ultralight_plugin_api_table),
    "Detected API method hash collision!");

constexpr HashtableApiInterface mf_ultralight_plugin_api_interface{
    {
        .api_version_major = 0,
        .api_version_minor = 0,
        .resolver_callback = &elf_resolve_from_hashtable,
    },
    mf_ultralight_plugin_api_table.cbegin(),
    mf_ultralight_plugin_api_table.cend(),
};

extern "C" const ElfApiInterface* mf_ultralight_plugin_api(void) {
    return &mf_ultralight_plugin_api_interface;
}
