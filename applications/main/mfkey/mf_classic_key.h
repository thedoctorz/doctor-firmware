#pragma once

#include <stdint.h>

// Minimal vendored MIFARE Classic key type.
//
// MFKey only needs this one 6-byte struct from lib/nfc. Our firmware does not
// export lib/nfc (it lives inside nfc.fap), so rather than drag the whole
// mf_classic.h -> iso14443_3a.h header cascade into this standalone fap, we
// vendor the single stable type here. The 6-byte Crypto1 key is part of the
// saved-file ABI and does not change.
#define MF_CLASSIC_KEY_SIZE (6)

typedef struct {
    uint8_t data[MF_CLASSIC_KEY_SIZE];
} MfClassicKey;
