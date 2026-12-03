/**
 * @file nfc_protocol_support_extra.h
 * @brief Protocol-private extra scenes, loaded with the protocol plugin.
 *
 * The generic protocol-support scenes (info/read/emulate/...) already dispatch
 * into the loaded plugin. Everything that did not fit that set — dictionary
 * attacks, key dictionaries, detect-reader, nested more-info, unlock flows —
 * used to live in the app so every card paid for every attack. Each protocol
 * now publishes those handlers on NfcProtocolSupportBase.extra_scenes; the
 * app keeps the NfcScene IDs for navigation and forwards into the plugin.
 *
 * DES auth key-input/warn stay in the app: Felica and Ultralight share them.
 */
#pragma once

#include "nfc_protocol_support_base.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Build a static extra-scene table from a list macro.
 *
 * `list_macro` is one of the NFC_PROTOCOL_EXTRA_SCENES_* macros below. Scene
 * handlers are already declared via ADD_SCENE in nfc_scene_config.h; this
 * only fills `nfc_protocol_support_extra_scenes[]` in the current TU.
 */
#define NFC_PROTOCOL_EXTRA_ENTRY(name, id)       \
    {                                            \
        .scene_id = NfcScene##id,                \
        .on_enter = nfc_scene_##name##_on_enter, \
        .on_event = nfc_scene_##name##_on_event, \
        .on_exit = nfc_scene_##name##_on_exit,   \
    },

#define NFC_PROTOCOL_SUPPORT_EXTRA_TABLE(list_macro)                                  \
    static const NfcProtocolSupportExtraScene nfc_protocol_support_extra_scenes[] = { \
        list_macro(NFC_PROTOCOL_EXTRA_ENTRY)};

// Split by the radio part a scene uses, which decides the plugin build it is in.
#define NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC_POLL(X)                    \
    X(mf_classic_dict_attack, MfClassicDictAttack)                      \
    X(mf_classic_update_initial, MfClassicUpdateInitial)                \
    X(mf_classic_update_initial_success, MfClassicUpdateInitialSuccess) \
    X(mf_classic_update_initial_wrong_card, MfClassicUpdateInitialWrongCard)

// No radio at all: in the emulate build, which any saved card already has loaded. In the read
// build, Show Keys on a 4K dump left ~350 B of heap (35 KB plugin + a text-scroll line per row).
#define NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC_OFFLINE(X)           \
    X(mf_classic_show_keys, MfClassicShowKeys)                    \
    X(mf_classic_keys, MfClassicKeys)                             \
    X(mf_classic_keys_list, MfClassicKeysList)                    \
    X(mf_classic_keys_delete, MfClassicKeysDelete)                \
    X(mf_classic_keys_add, MfClassicKeysAdd)                      \
    X(mf_classic_keys_warn_duplicate, MfClassicKeysWarnDuplicate) \
    X(mf_classic_keys_import, MfClassicKeysImport)

#define NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC_LISTEN(X)        \
    X(mf_classic_detect_reader, MfClassicDetectReader)        \
    X(mf_classic_mfkey_nonces_info, MfClassicMfkeyNoncesInfo) \
    X(mf_classic_mfkey_complete, MfClassicMfkeyComplete)

#define NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC_EMULATE(X) \
    NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC_LISTEN(X)      \
    NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC_OFFLINE(X)

#define NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC(X)  \
    NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC_POLL(X) \
    NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC_EMULATE(X)

// Split by the radio part a scene uses, which decides the plugin build it is in. The read build
// is resident during the dictionary attack, the heap's low point (two MfPlusData copies, the
// poller, the dictionaries), so only the scenes that drive the poller live there; the screens
// with no radio at all ride along with the emulate build, which is loaded for any saved card.
#define NFC_PROTOCOL_EXTRA_SCENES_MF_PLUS_POLL(X)                 \
    X(mf_plus_dict_attack, MfPlusDictAttack)                      \
    X(mf_plus_update_initial, MfPlusUpdateInitial)                \
    X(mf_plus_update_initial_success, MfPlusUpdateInitialSuccess) \
    X(mf_plus_update_initial_wrong_card, MfPlusUpdateInitialWrongCard)

#define NFC_PROTOCOL_EXTRA_SCENES_MF_PLUS_OFFLINE(X) \
    X(mf_plus_show_keys, MfPlusShowKeys)             \
    X(mf_plus_more_info, MfPlusMoreInfo)             \
    X(mf_plus_iso4_info, MfPlusIso4Info)             \
    X(mf_plus_version, MfPlusVersion)                \
    X(mf_plus_keys, MfPlusKeys)                      \
    X(mf_plus_keys_list, MfPlusKeysList)             \
    X(mf_plus_keys_delete, MfPlusKeysDelete)         \
    X(mf_plus_keys_add, MfPlusKeysAdd)               \
    X(mf_plus_keys_warn_duplicate, MfPlusKeysWarnDuplicate)

#define NFC_PROTOCOL_EXTRA_SCENES_MF_PLUS(X)  \
    NFC_PROTOCOL_EXTRA_SCENES_MF_PLUS_POLL(X) \
    NFC_PROTOCOL_EXTRA_SCENES_MF_PLUS_OFFLINE(X)

// Split by the radio part a scene uses, which decides the plugin build it is in.
#define NFC_PROTOCOL_EXTRA_SCENES_MF_ULTRALIGHT_POLL(X)                    \
    X(mf_ultralight_c_dict_attack, MfUltralightCDictAttack)                \
    X(mf_ultralight_aes_dict_attack, MfUltralightAesDictAttack)            \
    X(mf_ultralight_aes_dict_attack_warn, MfUltralightAesDictAttackWarn)   \
    X(mf_ultralight_unlock_menu, MfUltralightUnlockMenu)                   \
    X(mf_ultralight_unlock_warn, MfUltralightUnlockWarn)                   \
    X(mf_ultralight_key_input, MfUltralightKeyInput)                       \
    X(mf_ultralight_c_keys, MfUltralightCKeys)                             \
    X(mf_ultralight_c_keys_list, MfUltralightCKeysList)                    \
    X(mf_ultralight_c_keys_delete, MfUltralightCKeysDelete)                \
    X(mf_ultralight_c_keys_add, MfUltralightCKeysAdd)                      \
    X(mf_ultralight_c_keys_warn_duplicate, MfUltralightCKeysWarnDuplicate) \
    X(mf_ultralight_aes_keys, MfUltralightAesKeys)                         \
    X(mf_ultralight_aes_keys_list, MfUltralightAesKeysList)                \
    X(mf_ultralight_aes_keys_delete, MfUltralightAesKeysDelete)            \
    X(mf_ultralight_aes_keys_add, MfUltralightAesKeysAdd)                  \
    X(mf_ultralight_aes_keys_warn_duplicate, MfUltralightAesKeysWarnDuplicate)

#define NFC_PROTOCOL_EXTRA_SCENES_MF_ULTRALIGHT_LISTEN(X) \
    X(mf_ultralight_capture_pass, MfUltralightCapturePass)

#define NFC_PROTOCOL_EXTRA_SCENES_MF_ULTRALIGHT(X)  \
    NFC_PROTOCOL_EXTRA_SCENES_MF_ULTRALIGHT_POLL(X) \
    NFC_PROTOCOL_EXTRA_SCENES_MF_ULTRALIGHT_LISTEN(X)

#define NFC_PROTOCOL_EXTRA_SCENES_MF_DESFIRE(X) \
    X(mf_desfire_more_info, MfDesfireMoreInfo)  \
    X(mf_desfire_app, MfDesfireApp)

#define NFC_PROTOCOL_EXTRA_SCENES_EMV(X) X(emv_transactions, EmvTransactions)

#define NFC_PROTOCOL_EXTRA_SCENES_SLIX(X) \
    X(slix_unlock_menu, SlixUnlockMenu)   \
    X(slix_key_input, SlixKeyInput)       \
    X(slix_unlock, SlixUnlock)            \
    X(slix_unlock_success, SlixUnlockSuccess)

#define NFC_PROTOCOL_EXTRA_SCENES_FELICA(X) \
    X(felica_more_info, FelicaMoreInfo)     \
    X(felica_system, FelicaSystem)

void nfc_protocol_support_extra_on_enter(NfcProtocol protocol, uint32_t scene_id, void* context);

bool nfc_protocol_support_extra_on_event(
    NfcProtocol protocol,
    uint32_t scene_id,
    void* context,
    SceneManagerEvent event);

void nfc_protocol_support_extra_on_exit(NfcProtocol protocol, uint32_t scene_id, void* context);

#ifdef __cplusplus
}
#endif
