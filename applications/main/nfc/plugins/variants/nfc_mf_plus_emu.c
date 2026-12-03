/*
 * emu build of the mf_plus protocol support plugin; see the build list in
 * helpers/protocol_support/mf_plus/mf_plus.c.
 */
#define NFC_PROTOCOL_SUPPORT_EMULATE_ONLY
// Handlers the other build uses are still compiled, just not referenced.
#pragma GCC diagnostic ignored "-Wunused-function"

#include "../../helpers/protocol_support/mf_plus/mf_plus.c"
