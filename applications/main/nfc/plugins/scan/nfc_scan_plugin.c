#include "../../helpers/nfc_scan_plugin.h"

#include <flipper_application/flipper_application.h>

#include <nfc/protocols/iso14443_3b/iso14443_3b_poller_defs.h>
#include <nfc/protocols/iso14443_4a/iso14443_4a_poller_defs.h>
#include <nfc/protocols/iso15693_3/iso15693_3_poller_defs.h>
#include <nfc/protocols/iso14443_4b/iso14443_4b_poller_defs.h>
#include <nfc/protocols/felica/felica_poller_defs.h>
#include <nfc/protocols/st25tb/st25tb_poller_defs.h>
#include <nfc/protocols/slix/slix_poller_defs.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_defs.h>
#include <nfc/protocols/mf_ultralight/mf_ultralight_poller_defs.h>
#include <nfc/protocols/mf_plus/mf_plus_poller_defs.h>
#include <nfc/protocols/mf_desfire/mf_desfire_poller_defs.h>
#include <nfc/protocols/ntag4xx/ntag4xx_poller_defs.h>
#include <nfc/protocols/type_4_tag/type_4_tag_poller_defs.h>
#include <nfc/protocols/emv/emv_poller_defs.h>
#include <nfc/protocols/texkom/texkom_poller_defs.h>

// The poller sources are compiled with NFC_POLLER_DETECT_ONLY (see
// application.fam), so these bases carry alloc/free/detect and run == NULL,
// except the parents that drive their children's detection and so keep run():
// ISO14443-3B (for 4B), ISO14443-4A (for Plus/DESFire/NTAG4xx/T4T/EMV) and
// ISO15693-3 (for SLIX).
static const NfcScanPlugin nfc_scan_plugin = {
    .pollers =
        {
            [NfcProtocolIso14443_3b] = &nfc_poller_iso14443_3b,
            [NfcProtocolIso14443_4a] = &nfc_poller_iso14443_4a,
            [NfcProtocolIso14443_4b] = &nfc_poller_iso14443_4b,
            [NfcProtocolIso15693_3] = &nfc_poller_iso15693_3,
            [NfcProtocolFelica] = &nfc_poller_felica,
            [NfcProtocolSt25tb] = &nfc_poller_st25tb,
            [NfcProtocolSlix] = &nfc_poller_slix,
            [NfcProtocolMfClassic] = &mf_classic_poller,
            [NfcProtocolMfUltralight] = &mf_ultralight_poller,
            [NfcProtocolMfPlus] = &mf_plus_poller,
            [NfcProtocolMfDesfire] = &mf_desfire_poller,
            [NfcProtocolNtag4xx] = &ntag4xx_poller,
            [NfcProtocolType4Tag] = &type_4_tag_poller,
            [NfcProtocolEmv] = &emv_poller,
            [NfcProtocolTexkom] = &nfc_poller_texkom,
        },
};

static const FlipperAppPluginDescriptor nfc_scan_plugin_descriptor = {
    .appid = NFC_SCAN_PLUGIN_APP_ID,
    .ep_api_version = NFC_SCAN_PLUGIN_API_VERSION,
    .entry_point = &nfc_scan_plugin,
};

const FlipperAppPluginDescriptor* nfc_scan_ep(void) {
    return &nfc_scan_plugin_descriptor;
}
