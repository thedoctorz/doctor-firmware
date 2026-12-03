// Protocol registration glue for the bundled lib/nfc core.
//
// Our firmware does not export lib/nfc (it lives inside nfc.fap), so this fap
// statically bundles the generic Nfc engine plus the ISO14443-3/4 A and B
// protocol chains. Our lib/nfc uses a runtime registry rather than the static
// nfc_*_defs tables: the NFC app host populates it by loading .fal plugins, but
// a standalone fap has none, so it registers directly from the bundled
// implementations the handful of protocols it uses.
//
// Passy (eMRTD passport reader) scans with nfc_scanner and then polls exactly
// NfcProtocolIso14443_4a and NfcProtocolIso14443_4b (see passy_scene_read.c).
// The scanner walks every NfcProtocol but nfc_poller_alloc_detect returns NULL
// for any protocol whose chain is not registered, so registering the 3a/3b
// parents and the 4a/4b children is sufficient and the rest are simply skipped.

#include <furi.h>
#include <nfc/protocols/nfc_protocol_registry.h>

#include <nfc/protocols/iso14443_3a/iso14443_3a_device_defs.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller_defs.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_listener_defs.h>

#include <nfc/protocols/iso14443_3b/iso14443_3b_device_defs.h>
#include <nfc/protocols/iso14443_3b/iso14443_3b_poller_defs.h>

#include <nfc/protocols/iso14443_4a/iso14443_4a_device_defs.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_poller_defs.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_listener_defs.h>

#include <nfc/protocols/iso14443_4b/iso14443_4b_device_defs.h>
#include <nfc/protocols/iso14443_4b/iso14443_4b_poller_defs.h>

// ISO14443-3B / -4B have no listener in lib/nfc (poller + device only); passy
// only polls, so a NULL listener is fine (the registry requires only .device).
static const NfcProtocolVtable passy_vtable_iso14443_3a = {
    .device = &nfc_device_iso14443_3a,
    .poller = &nfc_poller_iso14443_3a,
    .listener = &nfc_listener_iso14443_3a,
};

static const NfcProtocolVtable passy_vtable_iso14443_3b = {
    .device = &nfc_device_iso14443_3b,
    .poller = &nfc_poller_iso14443_3b,
    .listener = NULL,
};

static const NfcProtocolVtable passy_vtable_iso14443_4a = {
    .device = &nfc_device_iso14443_4a,
    .poller = &nfc_poller_iso14443_4a,
    .listener = &nfc_listener_iso14443_4a,
};

static const NfcProtocolVtable passy_vtable_iso14443_4b = {
    .device = &nfc_device_iso14443_4b,
    .poller = &nfc_poller_iso14443_4b,
    .listener = NULL,
};

// Called lazily by the registry on the first protocol lookup. lib/nfc's own
// nfc_protocol_builtins.c (which routes every protocol) is left out of this fap.
void nfc_protocol_registry_register_builtins(void) {
    nfc_protocol_registry_register(NfcProtocolIso14443_3a, &passy_vtable_iso14443_3a);
    nfc_protocol_registry_register(NfcProtocolIso14443_3b, &passy_vtable_iso14443_3b);
    nfc_protocol_registry_register(NfcProtocolIso14443_4a, &passy_vtable_iso14443_4a);
    nfc_protocol_registry_register(NfcProtocolIso14443_4b, &passy_vtable_iso14443_4b);
}
