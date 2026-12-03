/*
 * Sync build of the mf_classic protocol support plugin (nfc_mf_classic_sync.fal):
 * the device, the poller and the symbols card parsers import, with no scenes.
 *
 * Card parsers read a card through the synchronous poller API, which allocates
 * its own card data, poller and worker stack (about 13.5 KB). The Read scene
 * swaps the read build for this one while parsers read, so that memory is there
 * even for the largest parsers, then swaps back for the dictionary attack. No
 * scene ever runs on this build: ReadSuccess swaps to the emulate build.
 */
#define NFC_PROTOCOL_SUPPORT_SYNC_ONLY

#include "nfc/nfc_app_i.h"
#include "../../helpers/protocol_support/nfc_protocol_support_base.h"
#include "../../helpers/protocol_support/nfc_protocol_support_gui_common.h"

#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_defs.h>

const NfcProtocolSupportBase nfc_protocol_support_mf_classic = {
    .features = NfcProtocolFeatureEmulateFull | NfcProtocolFeatureMoreInfo |
                NfcProtocolFeatureWrite,

    .scene_info = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
    .scene_more_info = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
    .scene_read = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
    .scene_read_menu = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
    .scene_read_success = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
    .scene_saved_menu = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
    .scene_save_name = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
    .scene_emulate = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
    .scene_write = NFC_PROTOCOL_SUPPORT_SCENE_EMPTY,
};

static const NfcProtocolVtable nfc_protocol_vtable_mf_classic = {
    .device = &nfc_device_mf_classic,
    .poller = &mf_classic_poller,
    .listener = NULL,
};

const ElfApiInterface* mf_classic_plugin_api(void);

NFC_PROTOCOL_SUPPORT_PLUGIN_API(
    mf_classic,
    NfcProtocolMfClassic,
    &nfc_protocol_vtable_mf_classic,
    mf_classic_plugin_api);
