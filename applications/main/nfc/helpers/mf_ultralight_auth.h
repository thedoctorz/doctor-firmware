#pragma once

#include <string.h>

#include <furi.h>
#include <lib/nfc/protocols/mf_ultralight/mf_ultralight.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MfUltralightAuthTypeNone,
    MfUltralightAuthTypeReader,
    MfUltralightAuthTypeManual,
    MfUltralightAuthTypeXiaomi,
    MfUltralightAuthTypeAmiibo,
    MfUltralightAuthTypeUidReveal, // UL-AES: user-requested real-UID reveal (all-zero UIDRetrKey)
} MfUltralightAuthType;

/** What became of the authentication the user asked for, so the read result can say. */
/**
 * Cleared by whoever starts a read, not by mf_ultralight_auth_reset() - it belongs to the
 * read that produced it, and the credential reset runs after the result is drawn.
 */
typedef enum {
    MfUltralightAuthOutcomeNone, /**< None was requested. */
    /** Never read, but it is what clears a Failed left by an earlier attempt in the
     * same unlock flow - the unlock helper deliberately does not reset mid-flow. */
    MfUltralightAuthOutcomeSuccess,
    MfUltralightAuthOutcomeFailed, /**< Attempted and rejected; costs an attempt if AUTHLIM is set. */
    MfUltralightAuthOutcomeSkippedUid, /**< Not attempted: no password derivable from this UID. */
} MfUltralightAuthOutcome;

typedef struct {
    MfUltralightAuthType type;
    MfUltralightAuthPassword password;
    MfUltralightC3DesAuthKey tdes_key;
    MfUltralightAesKey aes_key;
    MfUltralightAuthPack pack;
    MfUltralightAuthOutcome outcome;
} MfUltralightAuth;

MfUltralightAuth* mf_ultralight_auth_alloc(void);

void mf_ultralight_auth_free(MfUltralightAuth* instance);

// Tiny and called from app-side read setup, so it is inlined here instead of
// living in the Ultralight plugin (which the FAP must not link against).
static inline void mf_ultralight_auth_reset(MfUltralightAuth* instance) {
    furi_assert(instance);

    instance->type = MfUltralightAuthTypeNone;
    memset(&instance->password, 0, sizeof(MfUltralightAuthPassword));
    memset(&instance->tdes_key, 0, sizeof(MfUltralightC3DesAuthKey));
    memset(&instance->aes_key, 0, sizeof(MfUltralightAesKey));
    memset(&instance->pack, 0, sizeof(MfUltralightAuthPack));
}

bool mf_ultralight_generate_amiibo_pass(MfUltralightAuth* instance, uint8_t* uid, uint16_t uid_len);

bool mf_ultralight_generate_xiaomi_pass(MfUltralightAuth* instance, uint8_t* uid, uint16_t uid_len);

#ifdef __cplusplus
}
#endif
