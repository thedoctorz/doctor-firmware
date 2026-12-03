#include "nfc/nfc_app_i.h"

#include <dolphin/dolphin.h>
#include <toolbox/keys_dict.h>

#define TAG "NfcMfcKeysImport"

// Two keys per sector of a 4K card.
#define NFC_MF_CLASSIC_KEYS_IMPORT_MAX (MF_CLASSIC_TOTAL_SECTORS_MAX * 2)

typedef struct {
    size_t candidates; /**< Distinct keys recovered from the card. */
    size_t known; /**< Of those, already in the system or user dictionary. */
    size_t added; /**< Appended to the user dictionary. */
    bool write_failed; /**< An append failed; the rest were not tried. */
} NfcMfClassicKeysImportStats;

/** Append `key` unless the buffer already holds it. Returns the new count. */
static size_t
    nfc_mf_classic_keys_import_push_unique(uint8_t* keys, size_t key_count, const uint8_t* key) {
    if(key_count == NFC_MF_CLASSIC_KEYS_IMPORT_MAX) return key_count;

    for(size_t i = 0; i < key_count; i++) {
        if(memcmp(keys + i * sizeof(MfClassicKey), key, sizeof(MfClassicKey)) == 0) {
            return key_count;
        }
    }

    memcpy(keys + key_count * sizeof(MfClassicKey), key, sizeof(MfClassicKey));
    return key_count + 1;
}

static size_t nfc_mf_classic_keys_import_collect(const MfClassicData* data, uint8_t* keys) {
    const uint8_t sector_num = mf_classic_get_total_sectors_num(data->type);

    size_t key_count = 0;
    for(uint8_t sector = 0; sector < sector_num; sector++) {
        const MfClassicSectorTrailer* sec_tr =
            mf_classic_get_sector_trailer_by_sector(data, sector);
        // Gated on the found masks, not on the bytes: an unrecovered slot is zero fill, while a
        // key that genuinely is all zeroes is a real key and has its mask bit set.
        if(FURI_BIT(data->key_a_mask, sector)) {
            key_count =
                nfc_mf_classic_keys_import_push_unique(keys, key_count, sec_tr->key_a.data);
        }
        if(FURI_BIT(data->key_b_mask, sector)) {
            key_count =
                nfc_mf_classic_keys_import_push_unique(keys, key_count, sec_tr->key_b.data);
        }
    }

    return key_count;
}

/**
 * Walk `dict` once, marking every candidate it already holds. Comparing the parsed bytes rather
 * than keys_dict_is_key_present()'s formatted strings also means a hand-edited lowercase-hex
 * line still counts as present.
 */
static void nfc_mf_classic_keys_import_mark_present(
    KeysDict* dict,
    const uint8_t* keys,
    size_t key_count,
    bool* known,
    size_t* known_count) {
    // A missing or empty dictionary reports no keys either way, and there is nothing to
    // compare against - the missing one also leaves keys_dict_alloc()'s stream closed.
    if(keys_dict_get_total_keys(dict) == 0) return;

    MfClassicKey dict_key;
    while(keys_dict_get_next_key(dict, dict_key.data, sizeof(MfClassicKey))) {
        for(size_t i = 0; i < key_count; i++) {
            if(known[i]) continue;
            if(memcmp(keys + i * sizeof(MfClassicKey), dict_key.data, sizeof(MfClassicKey)) != 0)
                continue;

            known[i] = true;
            (*known_count)++;
            break; // Candidates are deduplicated, so one match settles this dictionary line.
        }
    }
}

static void nfc_mf_classic_keys_import_run(
    const uint8_t* keys,
    size_t key_count,
    NfcMfClassicKeysImportStats* stats) {
    memset(stats, 0, sizeof(NfcMfClassicKeysImportStats));
    stats->candidates = key_count;
    if(key_count == 0) return;

    bool known[NFC_MF_CLASSIC_KEYS_IMPORT_MAX] = {};

    // Filtering against the system dictionary is what stops a default-keyed card from doubling
    // the user dictionary, so a missing one is worth a word: it is not fatal, but it means a
    // broken install, and every factory key on the card is about to look new.
    if(!keys_dict_check_presence(NFC_APP_MF_CLASSIC_DICT_SYSTEM_PATH)) {
        FURI_LOG_W(TAG, "System dictionary is missing");
    }
    KeysDict* system_dict = keys_dict_alloc(
        NFC_APP_MF_CLASSIC_DICT_SYSTEM_PATH, KeysDictModeOpenExisting, sizeof(MfClassicKey));
    nfc_mf_classic_keys_import_mark_present(system_dict, keys, key_count, known, &stats->known);
    keys_dict_free(system_dict);

    // One handle for both the read and the append, so the file is not walked a third time.
    KeysDict* user_dict = keys_dict_alloc(
        NFC_APP_MF_CLASSIC_DICT_USER_PATH, KeysDictModeOpenAlways, sizeof(MfClassicKey));
    nfc_mf_classic_keys_import_mark_present(user_dict, keys, key_count, known, &stats->known);

    for(size_t i = 0; i < key_count; i++) {
        if(known[i]) continue;

        if(!keys_dict_add_key(user_dict, keys + i * sizeof(MfClassicKey), sizeof(MfClassicKey))) {
            // Stop at the first failure: the cause (full SD, read-only card) applies to the
            // rest as well, and the count already written stays accurate.
            FURI_LOG_E(TAG, "Failed to add a key to the user dictionary");
            stats->write_failed = true;
            break;
        }
        stats->added++;
    }

    keys_dict_free(user_dict);
}

static void nfc_scene_mf_classic_keys_import_show_result(
    NfcApp* instance,
    const NfcMfClassicKeysImportStats* stats) {
    Popup* popup = instance->popup;

    if(stats->write_failed) {
        // The append stops at the first failure, so earlier keys are already on the card. Say how
        // many, or a partial save is indistinguishable from nothing having happened at all.
        notification_message(instance->notifications, &sequence_error);
        popup_set_icon(popup, 83, 22, &I_WarningDolphinFlip_45x42);
        popup_set_header(popup, "Save Failed", 64, 3, AlignCenter, AlignTop);
        snprintf(
            instance->text_store,
            sizeof(instance->text_store),
            "Saved %u of %u\nSD card full\nor read-only",
            (unsigned)stats->added,
            (unsigned)(stats->candidates - stats->known));
    } else {
        // The two counts are the point of the screen: they say whether this card's keys were
        // worth carrying in a dictionary every future attack has to walk.
        popup_set_header(
            popup,
            stats->added > 0 ? "Keys Saved" : "Nothing to Add",
            64,
            3,
            AlignCenter,
            AlignTop);
        snprintf(
            instance->text_store,
            sizeof(instance->text_store),
            "New keys: %u\nAlready known: %u",
            (unsigned)stats->added,
            (unsigned)stats->known);
    }

    popup_set_text(popup, instance->text_store, 4, 26, AlignLeft, AlignTop);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);
}

void nfc_scene_mf_classic_keys_import_on_enter(void* context) {
    NfcApp* instance = context;

    // Both dictionaries are read in full, and keys_dict_alloc() walks each one once more just to
    // count - the system dictionary alone is thousands of keys, read twice. Put the animated view
    // up first so the wait is not a frozen copy of the menu we came from.
    nfc_show_loading_label_popup(instance, "Saving keys to\nuser dictionary", true);

    uint8_t* keys = malloc(NFC_MF_CLASSIC_KEYS_IMPORT_MAX * sizeof(MfClassicKey));
    const size_t key_count = nfc_mf_classic_keys_import_collect(
        nfc_device_get_data(instance->nfc_device, NfcProtocolMfClassic), keys);

    NfcMfClassicKeysImportStats stats;
    nfc_mf_classic_keys_import_run(keys, key_count, &stats);
    free(keys);

    nfc_show_loading_label_popup(instance, NULL, false);

    FURI_LOG_I(
        TAG,
        "Added %u of %u keys, %u already known",
        (unsigned)stats.added,
        (unsigned)stats.candidates,
        (unsigned)stats.known);

    if(stats.added > 0) dolphin_deed(DolphinDeedNfcKeyAdd);
    nfc_scene_mf_classic_keys_import_show_result(instance, &stats);
}

bool nfc_scene_mf_classic_keys_import_on_event(void* context, SceneManagerEvent event) {
    UNUSED(context);
    UNUSED(event);

    // Nothing to consume: the work is done on enter, and Back returns to the menu that sent us.
    return false;
}

void nfc_scene_mf_classic_keys_import_on_exit(void* context) {
    NfcApp* instance = context;

    popup_reset(instance->popup);
}
