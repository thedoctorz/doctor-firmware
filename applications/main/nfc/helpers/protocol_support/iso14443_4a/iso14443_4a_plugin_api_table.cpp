#include <flipper_application/api_hashtable/api_hashtable.h>
#include <flipper_application/api_hashtable/compilesort.hpp>

#include "iso14443_4a_plugin_api_table_i.h"

static_assert(
    !has_hash_collisions(iso14443_4a_plugin_api_table),
    "Detected API method hash collision!");

constexpr HashtableApiInterface iso14443_4a_plugin_api_interface{
    {
        .api_version_major = 0,
        .api_version_minor = 0,
        .resolver_callback = &elf_resolve_from_hashtable,
    },
    iso14443_4a_plugin_api_table.cbegin(),
    iso14443_4a_plugin_api_table.cend(),
};

extern "C" const ElfApiInterface* iso14443_4a_plugin_api(void) {
    return &iso14443_4a_plugin_api_interface;
}
