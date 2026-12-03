#include "nfc_protocol_loader.h"
#include "nfc_api_resolver.h"
#include "nfc_scan_plugin.h"

#include "protocol_support/nfc_protocol_support_base.h"
#include "protocol_support/nfc_protocol_support.h"

#include <furi.h>
#include <core/memmgr.h>
#include <flipper_application/plugins/plugin_manager.h>
#include <nfc/protocols/nfc_protocol_registry.h>

#define TAG "NfcProtocolLoader"

typedef struct {
    PluginManager* manager;
    const NfcProtocolSupportPlugin* plugin;
} NfcProtocolLoaderEntry;

struct NfcProtocolLoader {
    NfcApiResolver* api_resolver;
    NfcProtocolLoaderEntry entries[NfcProtocolNum];
    PluginManager* scan_manager;
    // Which build to load next (NfcProtocolBuild); only meaningful for
    // protocols with variants, whose default is the read build.
    uint8_t build[NfcProtocolNum];
};

/** Protocols that ship _read and _emu builds next to the full plugin (MIFARE
 * Classic also ships _sync, see NfcProtocolBuildSync). */
static bool nfc_protocol_loader_has_variants(NfcProtocol protocol) {
    return protocol == NfcProtocolMfUltralight || protocol == NfcProtocolMfClassic ||
           protocol == NfcProtocolMfPlus;
}

static NfcProtocolBuild nfc_protocol_loader_default_build(NfcProtocol protocol) {
    // The emulate build also carries the info and menu screens, so it is what
    // a saved card needs; reading swaps to the read build explicitly.
    return nfc_protocol_loader_has_variants(protocol) ? NfcProtocolBuildEmulate :
                                                        NfcProtocolBuildFull;
}

static void nfc_protocol_loader_unload(NfcProtocol protocol, void* context);

/**
 * @brief Load a protocol's plugin.
 *
 * One PluginManager per protocol: a manager frees every plugin it owns at once,
 * and these have to be loaded and unloaded independently of each other.
 *
 * A failed load is not remembered. Running out of memory partway through a scan
 * is transient - reclaiming the protocols that were only probed frees enough to
 * try again - and caching the failure would disable the protocol for the rest of
 * the session.
 */
static const NfcProtocolSupportPlugin*
    nfc_protocol_loader_load(NfcProtocolLoader* instance, NfcProtocol protocol) {
    if(protocol >= NfcProtocolNum) return NULL;

    NfcProtocolLoaderEntry* entry = &instance->entries[protocol];
    if(entry->plugin != NULL) return entry->plugin;

    const char* protocol_name = nfc_protocol_support_plugin_names[protocol];
    if(protocol_name == NULL) return NULL;

    static const char* const suffixes[] = {
        [NfcProtocolBuildFull] = "",
        [NfcProtocolBuildRead] = "_read",
        [NfcProtocolBuildEmulate] = "_emu",
        [NfcProtocolBuildSync] = "_sync",
    };
    FuriString* path = furi_string_alloc_printf(
        APP_ASSETS_PATH("plugins/nfc_%s%s.fal"),
        protocol_name,
        suffixes[instance->build[protocol]]);

    // Two attempts: the second one after handing back the memory held by
    // protocols nothing is using any more.
    for(size_t attempt = 0; attempt < 2 && entry->plugin == NULL; ++attempt) {
        if(attempt > 0 && nfc_protocol_registry_reclaim() == 0) break;

        // The plugin imports its parent's symbols, so a parent that is not
        // compiled into the app has to be resident first. Resolving it through
        // the registry loads and registers it (recursively, for grandparents).
        // Done inside the loop: the reclaim above may have unloaded it.
        NfcProtocol parent = nfc_protocol_get_parent(protocol);
        if(parent != NfcProtocolInvalid && nfc_protocol_registry_get_device(parent) == NULL) {
            FURI_LOG_E(
                TAG, "%s: parent %s unavailable", protocol_name, nfc_protocol_get_name(parent));
            break;
        }

        FURI_LOG_I(
            TAG,
            "Load %s: free %zu, max block %zu",
            protocol_name,
            memmgr_get_free_heap(),
            memmgr_heap_get_max_free_block());

        entry->manager = plugin_manager_alloc(
            NFC_PROTOCOL_SUPPORT_PLUGIN_APP_ID,
            NFC_PROTOCOL_SUPPORT_PLUGIN_API_VERSION,
            nfc_api_resolver_get(instance->api_resolver));

        if(plugin_manager_load_single(entry->manager, furi_string_get_cstr(path)) ==
           PluginManagerErrorNone) {
            const NfcProtocolSupportPlugin* plugin = plugin_manager_get_ep(entry->manager, 0);
            if(plugin != NULL && plugin->protocol == protocol) {
                entry->plugin = plugin;
                if(plugin->api != NULL) {
                    // Publish the plugin's own symbols so card parsers loaded
                    // later resolve against the protocol they are parsing.
                    nfc_api_resolver_add(instance->api_resolver, plugin->api());
                }
                break;
            }
            FURI_LOG_E(TAG, "%s: bad plugin descriptor", protocol_name);
            plugin_manager_free(entry->manager);
            entry->manager = NULL;
            break;
        }

        FURI_LOG_W(
            TAG,
            "Failed to load %s (attempt %zu), free heap %zu",
            furi_string_get_cstr(path),
            attempt + 1,
            memmgr_get_free_heap());
        plugin_manager_free(entry->manager);
        entry->manager = NULL;
    }

    furi_string_free(path);
    return entry->plugin;
}

static void nfc_protocol_loader_unload(NfcProtocol protocol, void* context) {
    NfcProtocolLoader* instance = context;
    NfcProtocolLoaderEntry* entry = &instance->entries[protocol];

    if(entry->manager == NULL) return;

    if(entry->plugin != NULL && entry->plugin->api != NULL) {
        // Must come out before the code it points into is freed.
        nfc_api_resolver_remove(instance->api_resolver, entry->plugin->api());
    }

    plugin_manager_free(entry->manager);
    entry->manager = NULL;
    entry->plugin = NULL;
    // The next on-demand load (a file, a read) starts from the default build.
    instance->build[protocol] = nfc_protocol_loader_default_build(protocol);
}

static bool nfc_protocol_loader_registry_callback(NfcProtocol protocol, void* context) {
    NfcProtocolLoader* instance = context;

    const NfcProtocolSupportPlugin* plugin = nfc_protocol_loader_load(instance, protocol);
    if(plugin == NULL) return false;

    if(plugin->vtable == NULL) {
        // The plugin only carries UI code, so this protocol is missing from the
        // build entirely - it is neither compiled in nor shipped in a plugin.
        FURI_LOG_E(
            TAG,
            "%s carries no protocol implementation",
            nfc_protocol_support_plugin_names[protocol]);
        return false;
    }

    nfc_protocol_registry_register(protocol, plugin->vtable);
    return true;
}

const NfcProtocolSupportPlugin*
    nfc_protocol_loader_get_plugin(NfcProtocolLoader* instance, NfcProtocol protocol) {
    furi_check(instance);

    const NfcProtocolSupportPlugin* plugin = nfc_protocol_loader_load(instance, protocol);
    if(plugin != NULL && plugin->vtable != NULL &&
       !nfc_protocol_registry_is_registered(protocol)) {
        // Builtins must be installed first, otherwise this register() is
        // treated as a builtin (see nfc_protocol_registry_register).
        (void)nfc_protocol_registry_get_device(NfcProtocolIso14443_3a);
        nfc_protocol_registry_register(protocol, plugin->vtable);
    }
    return plugin;
}

bool nfc_protocol_loader_build_differs(
    NfcProtocolLoader* instance,
    NfcProtocol protocol,
    NfcProtocolBuild build,
    bool exact) {
    furi_check(instance);
    if(protocol >= NfcProtocolNum || !nfc_protocol_loader_has_variants(protocol)) return false;

    const NfcProtocolBuild current = instance->build[protocol];
    if(current == build) return false;
    // The full build does everything the read build does.
    if(!exact && build == NfcProtocolBuildRead && current == NfcProtocolBuildFull) return false;
    return true;
}

bool nfc_protocol_loader_set_build(
    NfcProtocolLoader* instance,
    NfcProtocol protocol,
    NfcProtocolBuild build) {
    furi_check(instance);
    if(!nfc_protocol_loader_build_differs(instance, protocol, build, true)) return true;

    NfcProtocolLoaderEntry* entry = &instance->entries[protocol];
    if(entry->plugin == NULL) {
        // Nothing resident: the next load simply picks this build.
        instance->build[protocol] = build;
        return true;
    }

    // An NfcDevice may hold this protocol's data (and a registry user), so this
    // is a swap rather than a reclaim: drop the old build's code, keep the data,
    // and register the new build's vtable, whose device ops take the data over.
    // The caller has stopped every poller/listener and released the UI pin.
    const NfcProtocolBuild previous = instance->build[protocol];
    const bool registered = nfc_protocol_registry_is_registered(protocol);
    if(registered) nfc_protocol_registry_unregister(protocol);
    nfc_protocol_loader_unload(protocol, instance);

    instance->build[protocol] = build;
    const NfcProtocolSupportPlugin* plugin = nfc_protocol_loader_load(instance, protocol);
    const bool switched = (plugin != NULL);
    if(!switched) {
        FURI_LOG_W(
            TAG,
            "Cannot load build %d of %s, restoring %d",
            build,
            nfc_protocol_support_plugin_names[protocol],
            previous);
        instance->build[protocol] = previous;
        plugin = nfc_protocol_loader_load(instance, protocol);
    }
    if(registered) {
        // Data is held with no implementation to free or save it: nothing sane
        // is left to do, so stop here rather than call through NULL later.
        furi_check(plugin && plugin->vtable, "NFC protocol plugin lost");
        nfc_protocol_registry_register(protocol, plugin->vtable);
    }
    return switched;
}

NfcProtocolLoader* nfc_protocol_loader_alloc(NfcApiResolver* api_resolver) {
    furi_check(api_resolver);

    NfcProtocolLoader* instance = malloc(sizeof(NfcProtocolLoader));
    instance->api_resolver = api_resolver;
    for(size_t i = 0; i < NfcProtocolNum; i++) {
        instance->build[i] = nfc_protocol_loader_default_build((NfcProtocol)i);
    }

    nfc_protocol_registry_set_loader(
        nfc_protocol_loader_registry_callback, nfc_protocol_loader_unload, instance);

    return instance;
}

bool nfc_protocol_loader_load_scan_pack(NfcProtocolLoader* instance) {
    furi_check(instance);
    if(instance->scan_manager) return true;

    // Nothing may be running a protocol here, so whatever is mapped is only
    // left over from the previous card.
    nfc_protocol_registry_reclaim();

    FURI_LOG_D(
        TAG,
        "Scan pack load: free %zu, max block %zu",
        memmgr_get_free_heap(),
        memmgr_heap_get_max_free_block());

    instance->scan_manager = plugin_manager_alloc(
        NFC_SCAN_PLUGIN_APP_ID,
        NFC_SCAN_PLUGIN_API_VERSION,
        nfc_api_resolver_get(instance->api_resolver));

    if(plugin_manager_load_single(
           instance->scan_manager, APP_ASSETS_PATH("plugins/nfc_scan.fal")) !=
       PluginManagerErrorNone) {
        FURI_LOG_E(TAG, "Failed to load scan pack, free %zu", memmgr_get_free_heap());
        plugin_manager_free(instance->scan_manager);
        instance->scan_manager = NULL;
        return false;
    }

    const NfcScanPlugin* pack = plugin_manager_get_ep(instance->scan_manager, 0);
    for(NfcProtocol protocol = 0; protocol < NfcProtocolNum; protocol++) {
        if(pack->pollers[protocol]) {
            nfc_protocol_registry_set_detect_poller(protocol, pack->pollers[protocol]);
        }
    }
    return true;
}

void nfc_protocol_loader_unload_scan_pack(NfcProtocolLoader* instance) {
    furi_check(instance);
    if(!instance->scan_manager) return;

    // The registry must stop pointing into the pack before it is freed.
    for(NfcProtocol protocol = 0; protocol < NfcProtocolNum; protocol++) {
        nfc_protocol_registry_set_detect_poller(protocol, NULL);
    }
    plugin_manager_free(instance->scan_manager);
    instance->scan_manager = NULL;
}

void nfc_protocol_loader_free(NfcProtocolLoader* instance) {
    furi_check(instance);

    nfc_protocol_loader_unload_scan_pack(instance);

    nfc_protocol_registry_set_loader(NULL, NULL, NULL);

    for(size_t i = 0; i < NfcProtocolNum; ++i) {
        nfc_protocol_loader_unload((NfcProtocol)i, instance);
    }

    free(instance);
}
