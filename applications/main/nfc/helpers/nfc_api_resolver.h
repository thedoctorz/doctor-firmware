#pragma once

#include <flipper_application/elf/elf_api_interface.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NfcApiResolver NfcApiResolver;

NfcApiResolver* nfc_api_resolver_alloc(void);

void nfc_api_resolver_free(NfcApiResolver* resolver);

void nfc_api_resolver_add(NfcApiResolver* resolver, const ElfApiInterface* interface);

void nfc_api_resolver_remove(NfcApiResolver* resolver, const ElfApiInterface* interface);

const ElfApiInterface* nfc_api_resolver_get(NfcApiResolver* resolver);

#ifdef __cplusplus
}
#endif
