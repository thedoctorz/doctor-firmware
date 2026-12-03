#include "nfc_protocol_registry.h"
#include "nfc_protocol_builtins.h"

#include <furi/furi.h>
#include <string.h>

typedef struct {
    const NfcProtocolVtable* vtable;
    uint8_t users;
    // Compiled into the binary rather than supplied by a plugin, so unloading
    // it would free nothing and lose the entry for good.
    bool builtin;
} NfcProtocolRegistryEntry;

static NfcProtocolRegistryEntry nfc_protocol_entries[NfcProtocolNum];
static NfcProtocolRegistryLoader nfc_protocol_loader;
static NfcProtocolRegistryUnloader nfc_protocol_unloader;
static void* nfc_protocol_loader_context;
static bool nfc_protocol_builtins_registered;
static const NfcPollerBase* nfc_protocol_detect_pollers[NfcProtocolNum];

void nfc_protocol_registry_set_loader(
    NfcProtocolRegistryLoader loader,
    NfcProtocolRegistryUnloader unloader,
    void* context) {
    nfc_protocol_loader = loader;
    nfc_protocol_unloader = unloader;
    nfc_protocol_loader_context = context;
}

static void nfc_protocol_registry_do_register(
    NfcProtocol protocol,
    const NfcProtocolVtable* vtable,
    bool builtin) {
    furi_check(protocol < NfcProtocolNum);
    furi_check(vtable);
    furi_check(vtable->device);
    // The name table in nfc_protocol.c is what identifies a saved file, so an
    // implementation whose own name disagrees with it would load and save under
    // different names. Catch that here rather than in the field.
    furi_check(strcmp(vtable->device->protocol_name, nfc_protocol_get_name(protocol)) == 0);

    nfc_protocol_entries[protocol].vtable = vtable;
    nfc_protocol_entries[protocol].builtin = builtin;
}

void nfc_protocol_registry_register(NfcProtocol protocol, const NfcProtocolVtable* vtable) {
    // Anything registering while the builtins are being installed is a builtin;
    // everything after that has come from the loader.
    nfc_protocol_registry_do_register(protocol, vtable, !nfc_protocol_builtins_registered);
}

void nfc_protocol_registry_unregister(NfcProtocol protocol) {
    furi_check(protocol < NfcProtocolNum);
    furi_check(!nfc_protocol_entries[protocol].builtin);
    nfc_protocol_entries[protocol].vtable = NULL;
}

bool nfc_protocol_registry_is_registered(NfcProtocol protocol) {
    return protocol < NfcProtocolNum && nfc_protocol_entries[protocol].vtable != NULL;
}

void nfc_protocol_registry_acquire(NfcProtocol protocol) {
    furi_check(protocol < NfcProtocolNum);
    furi_check(nfc_protocol_entries[protocol].users < UINT8_MAX);

    nfc_protocol_entries[protocol].users++;
}

void nfc_protocol_registry_release(NfcProtocol protocol) {
    furi_check(protocol < NfcProtocolNum);
    furi_check(nfc_protocol_entries[protocol].users > 0);

    nfc_protocol_entries[protocol].users--;
}

size_t nfc_protocol_registry_reclaim(void) {
    if(nfc_protocol_unloader == NULL) return 0;

    // A child plugin imports its parent's symbols, and only the child is
    // counted as a user (an NfcDevice acquires just its own protocol), so a
    // protocol in use pins its whole parent chain.
    bool pinned[NfcProtocolNum] = {0};
    for(NfcProtocol protocol = 0; protocol < NfcProtocolNum; ++protocol) {
        if(nfc_protocol_entries[protocol].users == 0) continue;
        for(NfcProtocol p = protocol; p != NfcProtocolInvalid; p = nfc_protocol_get_parent(p)) {
            pinned[p] = true;
        }
    }

    size_t reclaimed = 0;

    // Children before parents: parents have lower identifiers, and a child must
    // not outlive the parent whose code it was resolved against.
    for(size_t i = NfcProtocolNum; i-- > 0;) {
        NfcProtocol protocol = (NfcProtocol)i;
        NfcProtocolRegistryEntry* entry = &nfc_protocol_entries[protocol];
        if(entry->vtable == NULL || entry->builtin || pinned[protocol]) continue;

        entry->vtable = NULL;
        nfc_protocol_unloader(protocol, nfc_protocol_loader_context);
        reclaimed++;
    }

    return reclaimed;
}

/**
 * @brief Resolve a protocol, asking the loader for it on a miss.
 *
 * The loader is responsible for registering the protocol; if it fails to, the
 * lookup returns NULL and will be retried next time. That is deliberate - a
 * transient failure, such as running out of memory mid-scan, must not disable
 * the protocol for the rest of the session.
 */
static const NfcProtocolVtable* nfc_protocol_registry_resolve(NfcProtocol protocol) {
    if(protocol >= NfcProtocolNum) return NULL;

    // Registering lazily rather than from an init function keeps callers free of
    // any startup ordering requirement, so lookups behave exactly like the
    // static arrays this registry replaced.
    if(!nfc_protocol_builtins_registered) {
        nfc_protocol_registry_register_builtins();
        nfc_protocol_builtins_registered = true;
    }

    if(nfc_protocol_entries[protocol].vtable == NULL && nfc_protocol_loader != NULL) {
        nfc_protocol_loader(protocol, nfc_protocol_loader_context);
    }

    return nfc_protocol_entries[protocol].vtable;
}

const NfcDeviceBase* nfc_protocol_registry_get_device(NfcProtocol protocol) {
    const NfcProtocolVtable* vtable = nfc_protocol_registry_resolve(protocol);
    return vtable ? vtable->device : NULL;
}

const NfcPollerBase* nfc_protocol_registry_get_poller(NfcProtocol protocol) {
    const NfcProtocolVtable* vtable = nfc_protocol_registry_resolve(protocol);
    return vtable ? vtable->poller : NULL;
}

const NfcListenerBase* nfc_protocol_registry_get_listener(NfcProtocol protocol) {
    const NfcProtocolVtable* vtable = nfc_protocol_registry_resolve(protocol);
    return vtable ? vtable->listener : NULL;
}

void nfc_protocol_registry_set_detect_poller(NfcProtocol protocol, const NfcPollerBase* poller) {
    furi_check(protocol < NfcProtocolNum);
    furi_check(poller == NULL || (poller->alloc && poller->free && poller->detect));
    nfc_protocol_detect_pollers[protocol] = poller;
}

const NfcPollerBase* nfc_protocol_registry_get_detect_poller(NfcProtocol protocol) {
    if(protocol >= NfcProtocolNum) return NULL;

    if(!nfc_protocol_builtins_registered) {
        nfc_protocol_registry_register_builtins();
        nfc_protocol_builtins_registered = true;
    }

    const NfcProtocolVtable* vtable = nfc_protocol_entries[protocol].vtable;
    if(vtable != NULL && vtable->poller != NULL) return vtable->poller;
    return nfc_protocol_detect_pollers[protocol];
}
