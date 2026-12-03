#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <flipper_format/flipper_format.h>

#define SUBGHZ_PROTOCOL_FORD_V1_JLR_NAME "JLR V1"
#define FORD_V1_JLR_KEY_FIELD            "JLR Key"
#define FORD_V1_JLR_KEY_BYTES            16U

#define FORD_V1_JLR_COUNTER_MASK 0x00FFFFFFU

typedef struct {
    uint8_t button;
    uint32_t counter; // 24-bit
    uint32_t id;
} FordV1JlrPress;

uint16_t ford_v1_jlr_fold_id(uint32_t id);

const char* ford_v1_jlr_button_name(uint8_t button);

void ford_v1_jlr_plain_bytes(const FordV1JlrPress* press, uint8_t out[8]);
void ford_v1_jlr_decipher(const uint8_t payload[8], const uint8_t key[16], uint8_t plain[8]);
void ford_v1_jlr_encipher(const uint8_t plain[8], const uint8_t key[16], uint8_t payload[8]);

bool ford_v1_jlr_try_decipher(
    const uint8_t payload[8],
    uint16_t folded,
    const uint8_t key[16],
    FordV1JlrPress* out);

bool ford_v1_jlr_resolve(
    FlipperFormat* ff,
    const uint8_t payload[8],
    uint16_t folded,
    FordV1JlrPress* out,
    uint8_t key_out[16]);

bool ford_v1_jlr_flipper_needs_key(FlipperFormat* ff);
bool ford_v1_jlr_flipper_parse_key_text(const char* text, uint8_t key[16]);
bool ford_v1_jlr_flipper_accept_key(FlipperFormat* ff, const uint8_t key[16]);

bool ford_v1_jlr_key_db_save(const uint8_t key[16]);
