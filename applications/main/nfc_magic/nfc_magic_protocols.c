#include "nfc_magic_protocols.h"

#include <furi.h>
#include <nfc/protocols/nfc_protocol_registry.h>

#include <nfc/protocols/iso14443_3a/iso14443_3a.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_device_defs.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller_defs.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_listener_defs.h>

#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_defs.h>
#include <nfc/protocols/mf_classic/mf_classic_listener_defs.h>

// MIFARE Ultralight is only ever read as data here (feature/config helpers in
// gen4/dump), never polled, so its poller/listener are left out of the build and
// it is not registered.
#include <nfc/protocols/mf_ultralight/mf_ultralight.h>

// Our lib/nfc uses a runtime protocol registry instead of the static
// nfc_*_defs tables. The NFC app host populates it by loading .fal plugins; a
// standalone fap has no plugins, so it registers the handful of protocols it
// actually uses directly from the bundled implementations. NFC Magic only ever
// polls ISO14443-3A, MIFARE Classic and MIFARE Ultralight.
static const NfcProtocolVtable nfc_magic_vtable_iso14443_3a = {
    .device = &nfc_device_iso14443_3a,
    .poller = &nfc_poller_iso14443_3a,
    .listener = &nfc_listener_iso14443_3a,
};

static const NfcProtocolVtable nfc_magic_vtable_mf_classic = {
    .device = &nfc_device_mf_classic,
    .poller = &mf_classic_poller,
    .listener = &mf_classic_listener,
};

// The registry calls this lazily on the first protocol lookup (see
// nfc_protocol_registry_resolve). lib/nfc's own nfc_protocol_builtins.c, which
// normally defines it, routes every protocol and is left out of this fap, so we
// provide the function and register only the three protocols NFC Magic polls.
void nfc_protocol_registry_register_builtins(void) {
    nfc_protocol_registry_register(NfcProtocolIso14443_3a, &nfc_magic_vtable_iso14443_3a);
    nfc_protocol_registry_register(NfcProtocolMfClassic, &nfc_magic_vtable_mf_classic);
}

#include <nfc/helpers/nfc_data_generator.h>

// Trimmed replacement for lib/nfc's nfc_data_generator_fill_data. The full
// dispatcher routes Ultralight, MIFARE Plus and Texkom too, dragging those whole
// protocols into the fap; NFC Magic only ever generates a blank MIFARE Classic,
// so we route just that range and keep the other generators out of the build.
void nfc_data_generator_fill_data(NfcDataGeneratorType type, NfcDevice* nfc_device) {
    furi_check(type < NfcDataGeneratorTypeNum);
    furi_check(nfc_device);

    // NFC Magic only ever generates a blank MIFARE Classic (gen1a seeds a 1K).
    if(type >= NfcDataGeneratorTypeMfClassicMini && type <= NfcDataGeneratorTypeMfClassic4k_7b) {
        nfc_data_generator_fill_mf_classic(type, nfc_device);
    } else {
        furi_crash("nfc_magic: unsupported generator type");
    }
}
