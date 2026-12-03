/*
 * Emulate-only build of the mf_ultralight protocol support plugin. Same sources as
 * nfc_mf_ultralight.fal, minus everything the emulate scene does not need; see
 * NfcProtocolSupportPlugin.build.
 */
#define NFC_PROTOCOL_SUPPORT_EMULATE_ONLY
// Read/write/menu handlers are still compiled, just not referenced.
#pragma GCC diagnostic ignored "-Wunused-function"

#include "../../helpers/protocol_support/mf_ultralight/mf_ultralight.c"
