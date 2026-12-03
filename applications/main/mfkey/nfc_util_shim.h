#pragma once

#include <stdint.h>

static inline uint8_t nfc_util_even_parity8(uint8_t data) {
    return (uint8_t)(!__builtin_parity(data));
}
