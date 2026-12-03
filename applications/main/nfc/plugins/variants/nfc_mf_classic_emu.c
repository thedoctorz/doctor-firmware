/*
 * Emulate-only build of the mf_classic protocol support plugin. Same sources as
 * nfc_mf_classic.fal, minus everything the emulate scene does not need; see
 * NfcProtocolSupportPlugin.build.
 */
#define NFC_PROTOCOL_SUPPORT_EMULATE_ONLY
// Read/write/menu handlers are still compiled, just not referenced.
#pragma GCC diagnostic ignored "-Wunused-function"

#include "../../helpers/protocol_support/mf_classic/mf_classic.c"
