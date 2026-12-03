// Snapmaker U1 spool tag parser for the stock Flipper NFC app.
#include "nfc_supported_card_plugin.h"
#include <flipper_application/flipper_application.h>
#include <nfc/nfc_device.h>
#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_sync.h>
#include <furi.h>

// NOTE: upstream also writes an NTAG215 "OpenSpool" image to /ext/nfc so the spool
// can be reused on OpenSpool printers. That needs mf_ultralight + nfc_device_save
// resident during an mf_classic read, but in our fork each NFC protocol is its own
// on-demand .fal and only the mf_classic plugin is loaded while reading, so those
// symbols are not available here. The export is dropped; decode/display is kept.
// The OpenSpool/NDEF builders stay in the header for a future self-contained writer.

#include "snapmaker_parser.h"

static bool snapmaker_read(Nfc* nfc, NfcDevice* device) {
    furi_assert(nfc);
    furi_assert(device);

    bool ok = false;
    MfClassicData* data = mf_classic_alloc();
    nfc_device_copy_data(device, NfcProtocolMfClassic, data);
    // Heap: 496 bytes is too much for the 5 KB NFC thread stack (see flipper-bambu).
    MfClassicDeviceKeys* keys = malloc(sizeof(MfClassicDeviceKeys));

    do {
        if(data->type != MfClassicType1k) break;
        size_t uid_len = 0;
        const uint8_t* uid = nfc_device_get_uid(device, &uid_len);
        if(uid == NULL || uid_len != 4) break;

        uint8_t ka[SM_SECTORS][6], kb[SM_SECTORS][6];
        sm_derive_keys(uid, ka, kb);
        memset(keys, 0, sizeof(*keys));
        for(size_t s = 0; s < SM_SECTORS; s++) {
            memcpy(keys->key_a[s].data, ka[s], 6);
            memcpy(keys->key_b[s].data, kb[s], 6);
            FURI_BIT_SET(keys->key_a_mask, s);
            FURI_BIT_SET(keys->key_b_mask, s);
        }

        // One-block probe: wrong card means a cheap auth failure instead of 32 of them.
        MfClassicBlock probe;
        if(mf_classic_poller_sync_read_block(nfc, 1, &keys->key_a[0], MfClassicKeyTypeA, &probe) !=
           MfClassicErrorNone)
            break;

        MfClassicError err = mf_classic_poller_sync_read(nfc, keys, data);
        if(err != MfClassicErrorNone && err != MfClassicErrorPartialRead) break;
        for(size_t i = 0; i < SM_REQUIRED_BLOCK_COUNT; i++) {
            if(!mf_classic_is_block_read(data, SM_REQUIRED_BLOCKS[i])) goto done;
        }
        nfc_device_set_data(device, NfcProtocolMfClassic, data);
        ok = true;
    } while(false);
done:
    free(keys);
    mf_classic_free(data);
    return ok;
}

static bool snapmaker_parse(const NfcDevice* device, FuriString* out) {
    furi_assert(device);
    furi_assert(out);
    const MfClassicData* data = nfc_device_get_data(device, NfcProtocolMfClassic);
    if(data->type != MfClassicType1k) return false;
    for(size_t i = 0; i < SM_REQUIRED_BLOCK_COUNT; i++) {
        if(!mf_classic_is_block_read(data, SM_REQUIRED_BLOCKS[i])) return false;
    }
    // MfClassicBlock is a bare 16-byte array, so block[0..63] is the contiguous 1 KB image.
    SmFilament f;
    if(!sm_decode(data->block[0].data, &f)) return false;

    const char* sub = sm_sub_type_name(f.sub_type);
    furi_string_cat_printf(out, "\e#Snapmaker Filament\n");
    furi_string_cat_printf(out, "Vendor: %s\n", f.vendor);
    if(sub && sub[0]) {
        furi_string_cat_printf(out, "Type: %s %s\n", sm_main_type_name(f.main_type), sub);
    } else if(sub) {
        furi_string_cat_printf(out, "Type: %s\n", sm_main_type_name(f.main_type));
    } else {
        furi_string_cat_printf(
            out, "Type: %s (sub %u)\n", sm_main_type_name(f.main_type), f.sub_type);
    }
    for(uint8_t i = 0; i < f.color_count; i++) {
        if(f.color_count > 1) {
            furi_string_cat_printf(out, "Color %u: ", i + 1);
        } else {
            furi_string_cat_printf(out, "Color: ");
        }
        furi_string_cat_printf(out, "#%02X%02X%02X", f.rgb[i][0], f.rgb[i][1], f.rgb[i][2]);
        if(f.alpha != 0xFF) furi_string_cat_printf(out, " @ %u%%", (f.alpha * 100) / 255);
        furi_string_cat_printf(out, "\n");
    }
    furi_string_cat_printf(out, "Made: %s\n", f.mf_date);
    if(f.sku) furi_string_cat_printf(out, "SKU: %lu\n", (unsigned long)f.sku);

    furi_string_cat_printf(out, "\n\e#Printing\n");
    furi_string_cat_printf(out, "Hotend: %u-%u C\n", f.hotend_min, f.hotend_max);
    furi_string_cat_printf(
        out, "Layer 1: %u C, rest: %u C\n", f.first_layer_temp, f.other_layer_temp);
    furi_string_cat_printf(out, "Bed: %u C\n", f.bed_temp);
    furi_string_cat_printf(out, "Drying: %u C for %uh\n", f.dry_temp, f.dry_hours);

    furi_string_cat_printf(out, "\n\e#Spool\n");
    furi_string_cat_printf(out, "Weight: %ug\n", f.weight_g);
    if(f.length_m) furi_string_cat_printf(out, "Length: %um\n", f.length_m);
    furi_string_cat_printf(
        out, "Diameter: %u.%02umm\n", f.diameter_x100 / 100, f.diameter_x100 % 100);
    furi_string_cat_printf(out, "Signed: RSA key v%u (not verified)\n", f.rsa_key_version);

    return true;
}

static const NfcSupportedCardsPlugin snapmaker_plugin = {
    .protocol = NfcProtocolMfClassic,
    .verify = NULL,
    .read = snapmaker_read,
    .parse = snapmaker_parse,
};

static const FlipperAppPluginDescriptor snapmaker_plugin_descriptor = {
    .appid = NFC_SUPPORTED_CARD_PLUGIN_APP_ID,
    .ep_api_version = NFC_SUPPORTED_CARD_PLUGIN_API_VERSION,
    .entry_point = &snapmaker_plugin,
};

const FlipperAppPluginDescriptor* snapmaker_plugin_ep(void) {
    return &snapmaker_plugin_descriptor;
}
