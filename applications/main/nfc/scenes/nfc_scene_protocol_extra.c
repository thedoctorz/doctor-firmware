#include "../nfc_app_i.h"
#include "../helpers/protocol_support/nfc_protocol_support_extra.h"

#define NFC_PROTOCOL_EXTRA_STUB(name, id, protocol)                                        \
    void nfc_scene_##name##_on_enter(void* context) {                                      \
        nfc_protocol_support_extra_on_enter(NfcProtocol##protocol, NfcScene##id, context); \
    }                                                                                      \
    bool nfc_scene_##name##_on_event(void* context, SceneManagerEvent event) {             \
        return nfc_protocol_support_extra_on_event(                                        \
            NfcProtocol##protocol, NfcScene##id, context, event);                          \
    }                                                                                      \
    void nfc_scene_##name##_on_exit(void* context) {                                       \
        nfc_protocol_support_extra_on_exit(NfcProtocol##protocol, NfcScene##id, context);  \
    }

#define NFC_PROTOCOL_EXTRA_STUB_MF_CLASSIC(name, id) NFC_PROTOCOL_EXTRA_STUB(name, id, MfClassic)
#define NFC_PROTOCOL_EXTRA_STUB_MF_PLUS(name, id)    NFC_PROTOCOL_EXTRA_STUB(name, id, MfPlus)
#define NFC_PROTOCOL_EXTRA_STUB_MF_ULTRALIGHT(name, id) \
    NFC_PROTOCOL_EXTRA_STUB(name, id, MfUltralight)
#define NFC_PROTOCOL_EXTRA_STUB_MF_DESFIRE(name, id) NFC_PROTOCOL_EXTRA_STUB(name, id, MfDesfire)
#define NFC_PROTOCOL_EXTRA_STUB_EMV(name, id)        NFC_PROTOCOL_EXTRA_STUB(name, id, Emv)
#define NFC_PROTOCOL_EXTRA_STUB_SLIX(name, id)       NFC_PROTOCOL_EXTRA_STUB(name, id, Slix)
#define NFC_PROTOCOL_EXTRA_STUB_FELICA(name, id)     NFC_PROTOCOL_EXTRA_STUB(name, id, Felica)

NFC_PROTOCOL_EXTRA_SCENES_MF_CLASSIC(NFC_PROTOCOL_EXTRA_STUB_MF_CLASSIC)
NFC_PROTOCOL_EXTRA_SCENES_MF_PLUS(NFC_PROTOCOL_EXTRA_STUB_MF_PLUS)
NFC_PROTOCOL_EXTRA_SCENES_MF_ULTRALIGHT(NFC_PROTOCOL_EXTRA_STUB_MF_ULTRALIGHT)
NFC_PROTOCOL_EXTRA_SCENES_MF_DESFIRE(NFC_PROTOCOL_EXTRA_STUB_MF_DESFIRE)
NFC_PROTOCOL_EXTRA_SCENES_EMV(NFC_PROTOCOL_EXTRA_STUB_EMV)
NFC_PROTOCOL_EXTRA_SCENES_SLIX(NFC_PROTOCOL_EXTRA_STUB_SLIX)
NFC_PROTOCOL_EXTRA_SCENES_FELICA(NFC_PROTOCOL_EXTRA_STUB_FELICA)
