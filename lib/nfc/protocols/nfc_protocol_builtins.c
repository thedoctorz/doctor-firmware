#include "nfc_protocol_builtins.h"
#include "nfc_protocol_registry.h"

#if NFC_PROTOCOL_BUILTIN_ISO14443_3A
#include <nfc/protocols/iso14443_3a/iso14443_3a_device_defs.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller_defs.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_listener_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_ISO14443_3B
#include <nfc/protocols/iso14443_3b/iso14443_3b_device_defs.h>
#include <nfc/protocols/iso14443_3b/iso14443_3b_poller_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_ISO14443_4A
#include <nfc/protocols/iso14443_4a/iso14443_4a_device_defs.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_poller_defs.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_listener_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_ISO14443_4B
#include <nfc/protocols/iso14443_4b/iso14443_4b_device_defs.h>
#include <nfc/protocols/iso14443_4b/iso14443_4b_poller_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_ISO15693_3
#include <nfc/protocols/iso15693_3/iso15693_3_device_defs.h>
#include <nfc/protocols/iso15693_3/iso15693_3_poller_defs.h>
#include <nfc/protocols/iso15693_3/iso15693_3_listener_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_FELICA
#include <nfc/protocols/felica/felica.h>
#include <nfc/protocols/felica/felica_poller_defs.h>
#include <nfc/protocols/felica/felica_listener_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_MF_ULTRALIGHT
#include <nfc/protocols/mf_ultralight/mf_ultralight.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight_poller_defs.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight_listener_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_MF_CLASSIC
#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_defs.h>
#include <nfc/protocols/mf_classic/mf_classic_listener_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_MF_PLUS
#include <nfc/protocols/mf_plus/mf_plus.h>
#include <nfc/protocols/mf_plus/mf_plus_poller_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_MF_DESFIRE
#include <nfc/protocols/mf_desfire/mf_desfire.h>
#include <nfc/protocols/mf_desfire/mf_desfire_poller_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_SLIX
#include <nfc/protocols/slix/slix_device_defs.h>
#include <nfc/protocols/slix/slix_poller_defs.h>
#include <nfc/protocols/slix/slix_listener_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_ST25TB
#include <nfc/protocols/st25tb/st25tb.h>
#include <nfc/protocols/st25tb/st25tb_poller_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_NTAG4XX
#include <nfc/protocols/ntag4xx/ntag4xx.h>
#include <nfc/protocols/ntag4xx/ntag4xx_poller_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_TYPE_4_TAG
#include <nfc/protocols/type_4_tag/type_4_tag.h>
#include <nfc/protocols/type_4_tag/type_4_tag_poller_defs.h>
#include <nfc/protocols/type_4_tag/type_4_tag_listener_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_EMV
#include <nfc/protocols/emv/emv.h>
#include <nfc/protocols/emv/emv_poller_defs.h>
#endif

#if NFC_PROTOCOL_BUILTIN_ISO14443_3A
static const NfcProtocolVtable nfc_protocol_vtable_iso14443_3a = {
    .device = &nfc_device_iso14443_3a,
    .poller = &nfc_poller_iso14443_3a,
    .listener = &nfc_listener_iso14443_3a,
};
#endif

#if NFC_PROTOCOL_BUILTIN_ISO14443_3B
static const NfcProtocolVtable nfc_protocol_vtable_iso14443_3b = {
    .device = &nfc_device_iso14443_3b,
    .poller = &nfc_poller_iso14443_3b,
    .listener = NULL,
};
#endif

#if NFC_PROTOCOL_BUILTIN_ISO14443_4A
static const NfcProtocolVtable nfc_protocol_vtable_iso14443_4a = {
    .device = &nfc_device_iso14443_4a,
    .poller = &nfc_poller_iso14443_4a,
    .listener = &nfc_listener_iso14443_4a,
};
#endif

#if NFC_PROTOCOL_BUILTIN_ISO14443_4B
static const NfcProtocolVtable nfc_protocol_vtable_iso14443_4b = {
    .device = &nfc_device_iso14443_4b,
    .poller = &nfc_poller_iso14443_4b,
    .listener = NULL,
};
#endif

#if NFC_PROTOCOL_BUILTIN_ISO15693_3
static const NfcProtocolVtable nfc_protocol_vtable_iso15693_3 = {
    .device = &nfc_device_iso15693_3,
    .poller = &nfc_poller_iso15693_3,
    .listener = &nfc_listener_iso15693_3,
};
#endif

#if NFC_PROTOCOL_BUILTIN_FELICA
static const NfcProtocolVtable nfc_protocol_vtable_felica = {
    .device = &nfc_device_felica,
    .poller = &nfc_poller_felica,
    .listener = &nfc_listener_felica,
};
#endif

#if NFC_PROTOCOL_BUILTIN_MF_ULTRALIGHT
static const NfcProtocolVtable nfc_protocol_vtable_mf_ultralight = {
    .device = &nfc_device_mf_ultralight,
    .poller = &mf_ultralight_poller,
    .listener = &mf_ultralight_listener,
};
#endif

#if NFC_PROTOCOL_BUILTIN_MF_CLASSIC
static const NfcProtocolVtable nfc_protocol_vtable_mf_classic = {
    .device = &nfc_device_mf_classic,
    .poller = &mf_classic_poller,
    .listener = &mf_classic_listener,
};
#endif

#if NFC_PROTOCOL_BUILTIN_MF_PLUS
static const NfcProtocolVtable nfc_protocol_vtable_mf_plus = {
    .device = &nfc_device_mf_plus,
    .poller = &mf_plus_poller,
    .listener = NULL,
};
#endif

#if NFC_PROTOCOL_BUILTIN_MF_DESFIRE
static const NfcProtocolVtable nfc_protocol_vtable_mf_desfire = {
    .device = &nfc_device_mf_desfire,
    .poller = &mf_desfire_poller,
    .listener = NULL,
};
#endif

#if NFC_PROTOCOL_BUILTIN_SLIX
static const NfcProtocolVtable nfc_protocol_vtable_slix = {
    .device = &nfc_device_slix,
    .poller = &nfc_poller_slix,
    .listener = &nfc_listener_slix,
};
#endif

#if NFC_PROTOCOL_BUILTIN_ST25TB
static const NfcProtocolVtable nfc_protocol_vtable_st25tb = {
    .device = &nfc_device_st25tb,
    .poller = &nfc_poller_st25tb,
    .listener = NULL,
};
#endif

#if NFC_PROTOCOL_BUILTIN_NTAG4XX
static const NfcProtocolVtable nfc_protocol_vtable_ntag4xx = {
    .device = &nfc_device_ntag4xx,
    .poller = &ntag4xx_poller,
    .listener = NULL,
};
#endif

#if NFC_PROTOCOL_BUILTIN_TYPE_4_TAG
static const NfcProtocolVtable nfc_protocol_vtable_type_4_tag = {
    .device = &nfc_device_type_4_tag,
    .poller = &type_4_tag_poller,
    .listener = &nfc_listener_type_4_tag,
};
#endif

#if NFC_PROTOCOL_BUILTIN_EMV
static const NfcProtocolVtable nfc_protocol_vtable_emv = {
    .device = &nfc_device_emv,
    .poller = &emv_poller,
    .listener = NULL,
};
#endif

void nfc_protocol_registry_register_builtins(void) {
#if NFC_PROTOCOL_BUILTIN_ISO14443_3A
    nfc_protocol_registry_register(NfcProtocolIso14443_3a, &nfc_protocol_vtable_iso14443_3a);
#endif
#if NFC_PROTOCOL_BUILTIN_ISO14443_3B
    nfc_protocol_registry_register(NfcProtocolIso14443_3b, &nfc_protocol_vtable_iso14443_3b);
#endif
#if NFC_PROTOCOL_BUILTIN_ISO14443_4A
    nfc_protocol_registry_register(NfcProtocolIso14443_4a, &nfc_protocol_vtable_iso14443_4a);
#endif
#if NFC_PROTOCOL_BUILTIN_ISO14443_4B
    nfc_protocol_registry_register(NfcProtocolIso14443_4b, &nfc_protocol_vtable_iso14443_4b);
#endif
#if NFC_PROTOCOL_BUILTIN_ISO15693_3
    nfc_protocol_registry_register(NfcProtocolIso15693_3, &nfc_protocol_vtable_iso15693_3);
#endif
#if NFC_PROTOCOL_BUILTIN_FELICA
    nfc_protocol_registry_register(NfcProtocolFelica, &nfc_protocol_vtable_felica);
#endif
#if NFC_PROTOCOL_BUILTIN_MF_ULTRALIGHT
    nfc_protocol_registry_register(NfcProtocolMfUltralight, &nfc_protocol_vtable_mf_ultralight);
#endif
#if NFC_PROTOCOL_BUILTIN_MF_CLASSIC
    nfc_protocol_registry_register(NfcProtocolMfClassic, &nfc_protocol_vtable_mf_classic);
#endif
#if NFC_PROTOCOL_BUILTIN_MF_PLUS
    nfc_protocol_registry_register(NfcProtocolMfPlus, &nfc_protocol_vtable_mf_plus);
#endif
#if NFC_PROTOCOL_BUILTIN_MF_DESFIRE
    nfc_protocol_registry_register(NfcProtocolMfDesfire, &nfc_protocol_vtable_mf_desfire);
#endif
#if NFC_PROTOCOL_BUILTIN_SLIX
    nfc_protocol_registry_register(NfcProtocolSlix, &nfc_protocol_vtable_slix);
#endif
#if NFC_PROTOCOL_BUILTIN_ST25TB
    nfc_protocol_registry_register(NfcProtocolSt25tb, &nfc_protocol_vtable_st25tb);
#endif
#if NFC_PROTOCOL_BUILTIN_NTAG4XX
    nfc_protocol_registry_register(NfcProtocolNtag4xx, &nfc_protocol_vtable_ntag4xx);
#endif
#if NFC_PROTOCOL_BUILTIN_TYPE_4_TAG
    nfc_protocol_registry_register(NfcProtocolType4Tag, &nfc_protocol_vtable_type_4_tag);
#endif
#if NFC_PROTOCOL_BUILTIN_EMV
    nfc_protocol_registry_register(NfcProtocolEmv, &nfc_protocol_vtable_emv);
#endif
}
