#include "nfc_api_resolver.h"

#include <furi.h>
#include <loader/firmware_api/firmware_api.h>
#include "../api/nfc_app_api_interface.h"

#define NFC_API_RESOLVER_SLOTS 4

struct NfcApiResolver {
    ElfApiInterface api_interface;
    const ElfApiInterface* interfaces[NFC_API_RESOLVER_SLOTS];
};

static bool nfc_api_resolver_callback(
    const ElfApiInterface* interface,
    uint32_t hash,
    Elf32_Addr* address) {
    const NfcApiResolver* resolver = (const NfcApiResolver*)interface;
    for(size_t i = 0; i < NFC_API_RESOLVER_SLOTS; i++) {
        const ElfApiInterface* entry = resolver->interfaces[i];
        if(entry && entry->resolver_callback(entry, hash, address)) return true;
    }
    return false;
}

NfcApiResolver* nfc_api_resolver_alloc(void) {
    NfcApiResolver* resolver = malloc(sizeof(NfcApiResolver));
    resolver->api_interface.api_version_major = firmware_api_interface->api_version_major;
    resolver->api_interface.api_version_minor = firmware_api_interface->api_version_minor;
    resolver->api_interface.resolver_callback = nfc_api_resolver_callback;
    resolver->interfaces[0] = firmware_api_interface;
    resolver->interfaces[1] = nfc_application_api_interface;
    for(size_t i = 2; i < NFC_API_RESOLVER_SLOTS; i++)
        resolver->interfaces[i] = NULL;
    return resolver;
}

void nfc_api_resolver_free(NfcApiResolver* resolver) {
    furi_check(resolver);
    free(resolver);
}

void nfc_api_resolver_add(NfcApiResolver* resolver, const ElfApiInterface* interface) {
    furi_check(resolver);
    furi_check(interface);
    for(size_t i = 0; i < NFC_API_RESOLVER_SLOTS; i++) {
        if(resolver->interfaces[i] == interface) return;
    }
    for(size_t i = 2; i < NFC_API_RESOLVER_SLOTS; i++) {
        if(resolver->interfaces[i] == NULL) {
            resolver->interfaces[i] = interface;
            return;
        }
    }
    furi_crash("NFC resolver full");
}

void nfc_api_resolver_remove(NfcApiResolver* resolver, const ElfApiInterface* interface) {
    furi_check(resolver);
    furi_check(interface);
    for(size_t i = 2; i < NFC_API_RESOLVER_SLOTS; i++) {
        if(resolver->interfaces[i] == interface) resolver->interfaces[i] = NULL;
    }
}

const ElfApiInterface* nfc_api_resolver_get(NfcApiResolver* resolver) {
    furi_check(resolver);
    return &resolver->api_interface;
}
