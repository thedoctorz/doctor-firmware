/*
 * Compact stand-ins for the handful of mbedtls functions the NFC protocols use:
 * AES-128 (ECB/CBC), 2-key 3DES (ECB/CBC) and one-shot SHA-1.
 *
 * Why: nfc.fap and its plugins are loaded into RAM in full. Linking mbedtls
 * statically cost the MIFARE Ultralight plugin about 14 KB (unrolled SHA-1,
 * AES lookup tables, DES tables). These implementations are table-light and
 * loop-based, a few KB in total, and the few blocks an NFC authentication
 * handles make their lower speed irrelevant.
 *
 * They keep the mbedtls names, signatures and context structs, so protocol
 * code is unchanged: a plugin either links this file or fap_libs=["mbedtls"],
 * never both. scripts/tests/nfc_compact_crypto checks them against mbedtls.
 */
#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include <mbedtls/aes.h>
#include <mbedtls/des.h>
#include <mbedtls/sha1.h>

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* ---------------------------------------------------------------- AES-128 */

static const uint8_t aes_sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};

static uint8_t aes_xtime(uint8_t x) {
    return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0x00));
}

static uint8_t aes_mul(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    while(b) {
        if(b & 1) r ^= a;
        a = aes_xtime(a);
        b >>= 1;
    }
    return r;
}

// The inverse S-box is the S-box's inverse permutation; search instead of a
// second 256-byte table. Only decryption pays, and only 16 lookups a round.
static uint8_t aes_inv_sbox(uint8_t v) {
    for(unsigned i = 0; i < 256; i++) {
        if(aes_sbox[i] == v) return (uint8_t)i;
    }
    return 0;
}

#define AES128_ROUNDS   10
#define AES128_RK_BYTES (16 * (AES128_ROUNDS + 1))

static uint8_t* aes_round_keys(mbedtls_aes_context* ctx) {
    return (uint8_t*)ctx->buf;
}

static int
    aes_expand_key(mbedtls_aes_context* ctx, const unsigned char* key, unsigned int keybits) {
    if(keybits != 128) return MBEDTLS_ERR_AES_INVALID_KEY_LENGTH;

    uint8_t* rk = aes_round_keys(ctx);
    memcpy(rk, key, 16);
    uint8_t rcon = 0x01;
    for(unsigned i = 16; i < AES128_RK_BYTES; i += 4) {
        uint8_t t[4] = {rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1]};
        if(i % 16 == 0) {
            uint8_t first = t[0];
            t[0] = aes_sbox[t[1]] ^ rcon;
            t[1] = aes_sbox[t[2]];
            t[2] = aes_sbox[t[3]];
            t[3] = aes_sbox[first];
            rcon = aes_xtime(rcon);
        }
        for(unsigned j = 0; j < 4; j++)
            rk[i + j] = rk[i + j - 16] ^ t[j];
    }
    ctx->nr = AES128_ROUNDS;
    ctx->rk_offset = 0;
    return 0;
}

static void aes_add_round_key(uint8_t s[16], const uint8_t* rk) {
    for(unsigned i = 0; i < 16; i++)
        s[i] ^= rk[i];
}

// State is column-major, as the input bytes arrive: s[4 * column + row].
static void aes_shift_rows(uint8_t s[16], bool inverse) {
    for(unsigned r = 1; r < 4; r++) {
        uint8_t row[4];
        for(unsigned c = 0; c < 4; c++)
            row[c] = s[4 * c + r];
        for(unsigned c = 0; c < 4; c++) {
            unsigned from = inverse ? (c + 4 - r) % 4 : (c + r) % 4;
            s[4 * c + r] = row[from];
        }
    }
}

static void aes_mix_columns(uint8_t s[16], bool inverse) {
    for(unsigned c = 0; c < 4; c++) {
        uint8_t* col = &s[4 * c];
        uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        if(inverse) {
            col[0] = aes_mul(a0, 14) ^ aes_mul(a1, 11) ^ aes_mul(a2, 13) ^ aes_mul(a3, 9);
            col[1] = aes_mul(a0, 9) ^ aes_mul(a1, 14) ^ aes_mul(a2, 11) ^ aes_mul(a3, 13);
            col[2] = aes_mul(a0, 13) ^ aes_mul(a1, 9) ^ aes_mul(a2, 14) ^ aes_mul(a3, 11);
            col[3] = aes_mul(a0, 11) ^ aes_mul(a1, 13) ^ aes_mul(a2, 9) ^ aes_mul(a3, 14);
        } else {
            uint8_t all = a0 ^ a1 ^ a2 ^ a3;
            col[0] = a0 ^ all ^ aes_xtime(a0 ^ a1);
            col[1] = a1 ^ all ^ aes_xtime(a1 ^ a2);
            col[2] = a2 ^ all ^ aes_xtime(a2 ^ a3);
            col[3] = a3 ^ all ^ aes_xtime(a3 ^ a0);
        }
    }
}

static void aes_encrypt_block(mbedtls_aes_context* ctx, const uint8_t in[16], uint8_t out[16]) {
    const uint8_t* rk = aes_round_keys(ctx);
    uint8_t s[16];
    memcpy(s, in, 16);
    aes_add_round_key(s, rk);
    for(unsigned round = 1; round <= AES128_ROUNDS; round++) {
        for(unsigned i = 0; i < 16; i++)
            s[i] = aes_sbox[s[i]];
        aes_shift_rows(s, false);
        if(round != AES128_ROUNDS) aes_mix_columns(s, false);
        aes_add_round_key(s, rk + 16 * round);
    }
    memcpy(out, s, 16);
}

static void aes_decrypt_block(mbedtls_aes_context* ctx, const uint8_t in[16], uint8_t out[16]) {
    const uint8_t* rk = aes_round_keys(ctx);
    uint8_t s[16];
    memcpy(s, in, 16);
    aes_add_round_key(s, rk + 16 * AES128_ROUNDS);
    for(unsigned round = AES128_ROUNDS; round >= 1; round--) {
        aes_shift_rows(s, true);
        for(unsigned i = 0; i < 16; i++)
            s[i] = aes_inv_sbox(s[i]);
        aes_add_round_key(s, rk + 16 * (round - 1));
        if(round != 1) aes_mix_columns(s, true);
    }
    memcpy(out, s, 16);
}

void mbedtls_aes_init(mbedtls_aes_context* ctx) {
    memset(ctx, 0, sizeof(*ctx));
}

void mbedtls_aes_free(mbedtls_aes_context* ctx) {
    if(ctx) memset(ctx, 0, sizeof(*ctx));
}

// Both directions use the encryption schedule: decryption runs the inverse
// cipher over it, so setkey_dec does not need a separate schedule.
int mbedtls_aes_setkey_enc(
    mbedtls_aes_context* ctx,
    const unsigned char* key,
    unsigned int keybits) {
    return aes_expand_key(ctx, key, keybits);
}

int mbedtls_aes_setkey_dec(
    mbedtls_aes_context* ctx,
    const unsigned char* key,
    unsigned int keybits) {
    return aes_expand_key(ctx, key, keybits);
}

int mbedtls_aes_crypt_ecb(
    mbedtls_aes_context* ctx,
    int mode,
    const unsigned char input[16],
    unsigned char output[16]) {
    if(mode == MBEDTLS_AES_ENCRYPT) {
        aes_encrypt_block(ctx, input, output);
    } else {
        aes_decrypt_block(ctx, input, output);
    }
    return 0;
}

int mbedtls_aes_crypt_cbc(
    mbedtls_aes_context* ctx,
    int mode,
    size_t length,
    unsigned char iv[16],
    const unsigned char* input,
    unsigned char* output) {
    if(length % 16) return MBEDTLS_ERR_AES_INVALID_INPUT_LENGTH;

    uint8_t block[16];
    for(size_t off = 0; off < length; off += 16) {
        if(mode == MBEDTLS_AES_ENCRYPT) {
            for(unsigned i = 0; i < 16; i++)
                block[i] = input[off + i] ^ iv[i];
            aes_encrypt_block(ctx, block, output + off);
            memcpy(iv, output + off, 16);
        } else {
            uint8_t next_iv[16];
            memcpy(next_iv, input + off, 16);
            aes_decrypt_block(ctx, input + off, block);
            for(unsigned i = 0; i < 16; i++)
                output[off + i] = block[i] ^ iv[i];
            memcpy(iv, next_iv, 16);
        }
    }
    return 0;
}

/* ------------------------------------------------------------- 2-key 3DES */

// Standard DES tables, 1-based bit positions counted from the MSB.
static const uint8_t des_ip[64] = {58, 50, 42, 34, 26, 18, 10, 2, 60, 52, 44, 36, 28, 20, 12, 4,
                                   62, 54, 46, 38, 30, 22, 14, 6, 64, 56, 48, 40, 32, 24, 16, 8,
                                   57, 49, 41, 33, 25, 17, 9,  1, 59, 51, 43, 35, 27, 19, 11, 3,
                                   61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7};

static const uint8_t des_fp[64] = {40, 8, 48, 16, 56, 24, 64, 32, 39, 7, 47, 15, 55, 23, 63, 31,
                                   38, 6, 46, 14, 54, 22, 62, 30, 37, 5, 45, 13, 53, 21, 61, 29,
                                   36, 4, 44, 12, 52, 20, 60, 28, 35, 3, 43, 11, 51, 19, 59, 27,
                                   34, 2, 42, 10, 50, 18, 58, 26, 33, 1, 41, 9,  49, 17, 57, 25};

static const uint8_t des_e[48] = {32, 1,  2,  3,  4,  5,  4,  5,  6,  7,  8,  9,  8,  9,  10, 11,
                                  12, 13, 12, 13, 14, 15, 16, 17, 16, 17, 18, 19, 20, 21, 20, 21,
                                  22, 23, 24, 25, 24, 25, 26, 27, 28, 29, 28, 29, 30, 31, 32, 1};

static const uint8_t des_p[32] = {16, 7, 20, 21, 29, 12, 28, 17, 1,  15, 23, 26, 5,  18, 31, 10,
                                  2,  8, 24, 14, 32, 27, 3,  9,  19, 13, 30, 6,  22, 11, 4,  25};

static const uint8_t des_pc1[56] = {57, 49, 41, 33, 25, 17, 9,  1,  58, 50, 42, 34, 26, 18,
                                    10, 2,  59, 51, 43, 35, 27, 19, 11, 3,  60, 52, 44, 36,
                                    63, 55, 47, 39, 31, 23, 15, 7,  62, 54, 46, 38, 30, 22,
                                    14, 6,  61, 53, 45, 37, 29, 21, 13, 5,  28, 20, 12, 4};

static const uint8_t des_pc2[48] = {14, 17, 11, 24, 1,  5,  3,  28, 15, 6,  21, 10,
                                    23, 19, 12, 4,  26, 8,  16, 7,  27, 20, 13, 2,
                                    41, 52, 31, 37, 47, 55, 30, 40, 51, 45, 33, 48,
                                    44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32};

static const uint8_t des_shifts[16] = {1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1};

// Two S-box entries per byte: 8 boxes x 64 entries x 4 bits = 256 bytes.
static const uint8_t des_sbox[8][32] = {
    {0xe4, 0xd1, 0x2f, 0xb8, 0x3a, 0x6c, 0x59, 0x07, 0x0f, 0x74, 0xe2,
     0xd1, 0xa6, 0xcb, 0x95, 0x38, 0x41, 0xe8, 0xd6, 0x2b, 0xfc, 0x97,
     0x3a, 0x50, 0xfc, 0x82, 0x49, 0x17, 0x5b, 0x3e, 0xa0, 0x6d},
    {0xf1, 0x8e, 0x6b, 0x34, 0x97, 0x2d, 0xc0, 0x5a, 0x3d, 0x47, 0xf2,
     0x8e, 0xc0, 0x1a, 0x69, 0xb5, 0x0e, 0x7b, 0xa4, 0xd1, 0x58, 0xc6,
     0x93, 0x2f, 0xd8, 0xa1, 0x3f, 0x42, 0xb6, 0x7c, 0x05, 0xe9},
    {0xa0, 0x9e, 0x63, 0xf5, 0x1d, 0xc7, 0xb4, 0x28, 0xd7, 0x09, 0x34,
     0x6a, 0x28, 0x5e, 0xcb, 0xf1, 0xd6, 0x49, 0x8f, 0x30, 0xb1, 0x2c,
     0x5a, 0xe7, 0x1a, 0xd0, 0x69, 0x87, 0x4f, 0xe3, 0xb5, 0x2c},
    {0x7d, 0xe3, 0x06, 0x9a, 0x12, 0x85, 0xbc, 0x4f, 0xd8, 0xb5, 0x6f,
     0x03, 0x47, 0x2c, 0x1a, 0xe9, 0xa6, 0x90, 0xcb, 0x7d, 0xf1, 0x3e,
     0x52, 0x84, 0x3f, 0x06, 0xa1, 0xd8, 0x94, 0x5b, 0xc7, 0x2e},
    {0x2c, 0x41, 0x7a, 0xb6, 0x85, 0x3f, 0xd0, 0xe9, 0xeb, 0x2c, 0x47,
     0xd1, 0x50, 0xfa, 0x39, 0x86, 0x42, 0x1b, 0xad, 0x78, 0xf9, 0xc5,
     0x63, 0x0e, 0xb8, 0xc7, 0x1e, 0x2d, 0x6f, 0x09, 0xa4, 0x53},
    {0xc1, 0xaf, 0x92, 0x68, 0x0d, 0x34, 0xe7, 0x5b, 0xaf, 0x42, 0x7c,
     0x95, 0x61, 0xde, 0x0b, 0x38, 0x9e, 0xf5, 0x28, 0xc3, 0x70, 0x4a,
     0x1d, 0xb6, 0x43, 0x2c, 0x95, 0xfa, 0xbe, 0x17, 0x60, 0x8d},
    {0x4b, 0x2e, 0xf0, 0x8d, 0x3c, 0x97, 0x5a, 0x61, 0xd0, 0xb7, 0x49,
     0x1a, 0xe3, 0x5c, 0x2f, 0x86, 0x14, 0xbd, 0xc3, 0x7e, 0xaf, 0x68,
     0x05, 0x92, 0x6b, 0xd8, 0x14, 0xa7, 0x95, 0x0f, 0xe2, 0x3c},
    {0xd2, 0x84, 0x6f, 0xb1, 0xa9, 0x3e, 0x50, 0xc7, 0x1f, 0xd8, 0xa3,
     0x74, 0xc5, 0x6b, 0x0e, 0x92, 0x7b, 0x41, 0x9c, 0xe2, 0x06, 0xad,
     0xf3, 0x58, 0x21, 0xe7, 0x4a, 0x8d, 0xfc, 0x90, 0x35, 0x6b},
};

static uint64_t
    des_permute(uint64_t in, const uint8_t* table, unsigned out_bits, unsigned in_bits) {
    uint64_t out = 0;
    for(unsigned i = 0; i < out_bits; i++) {
        out = (out << 1) | ((in >> (in_bits - table[i])) & 1);
    }
    return out;
}

static uint8_t des_sbox_lookup(unsigned box, uint8_t six) {
    unsigned row = ((six & 0x20) >> 4) | (six & 0x01);
    unsigned col = (six >> 1) & 0x0f;
    unsigned idx = row * 16 + col;
    uint8_t pair = des_sbox[box][idx / 2];
    return (idx & 1) ? (pair & 0x0f) : (pair >> 4);
}

static uint32_t des_f(uint32_t r, uint64_t k) {
    uint64_t x = des_permute(r, des_e, 48, 32) ^ k;
    uint32_t s = 0;
    for(unsigned box = 0; box < 8; box++) {
        uint8_t six = (x >> (42 - 6 * box)) & 0x3f;
        s = (s << 4) | des_sbox_lookup(box, six);
    }
    return (uint32_t)des_permute(s, des_p, 32, 32);
}

static uint64_t des_load(const uint8_t* b) {
    uint64_t v = 0;
    for(unsigned i = 0; i < 8; i++)
        v = (v << 8) | b[i];
    return v;
}

static void des_store(uint64_t v, uint8_t* b) {
    for(int i = 7; i >= 0; i--) {
        b[i] = v & 0xff;
        v >>= 8;
    }
}

// 16 subkeys of 48 bits, kept as uint64 in mbedtls's uint32 sk[] storage.
static void des_schedule(const uint8_t key[8], uint64_t sk[16], bool decrypt) {
    uint64_t cd = des_permute(des_load(key), des_pc1, 56, 64);
    uint32_t c = (cd >> 28) & 0x0fffffff;
    uint32_t d = cd & 0x0fffffff;
    for(unsigned i = 0; i < 16; i++) {
        for(unsigned s = 0; s < des_shifts[i]; s++) {
            c = ((c << 1) | (c >> 27)) & 0x0fffffff;
            d = ((d << 1) | (d >> 27)) & 0x0fffffff;
        }
        uint64_t k = des_permute(((uint64_t)c << 28) | d, des_pc2, 48, 56);
        sk[decrypt ? 15 - i : i] = k;
    }
}

static uint64_t des_crypt(uint64_t block, const uint64_t sk[16]) {
    uint64_t ip = des_permute(block, des_ip, 64, 64);
    uint32_t l = ip >> 32;
    uint32_t r = (uint32_t)ip;
    for(unsigned i = 0; i < 16; i++) {
        uint32_t t = r;
        r = l ^ des_f(r, sk[i]);
        l = t;
    }
    return des_permute(((uint64_t)r << 32) | l, des_fp, 64, 64);
}

static uint64_t* des3_subkeys(mbedtls_des3_context* ctx) {
    return (uint64_t*)ctx->sk;
}

void mbedtls_des3_init(mbedtls_des3_context* ctx) {
    memset(ctx, 0, sizeof(*ctx));
}

void mbedtls_des3_free(mbedtls_des3_context* ctx) {
    if(ctx) memset(ctx, 0, sizeof(*ctx));
}

static void des3_set2key(mbedtls_des3_context* ctx, const unsigned char key[16], bool decrypt) {
    uint64_t* sk = des3_subkeys(ctx);
    // EDE: encrypt K1, decrypt K2, encrypt K1 (and the mirror for decryption).
    des_schedule(key, &sk[0], decrypt);
    des_schedule(key + 8, &sk[16], !decrypt);
    des_schedule(key, &sk[32], decrypt);
}

int mbedtls_des3_set2key_enc(mbedtls_des3_context* ctx, const unsigned char key[16]) {
    des3_set2key(ctx, key, false);
    return 0;
}

int mbedtls_des3_set2key_dec(mbedtls_des3_context* ctx, const unsigned char key[16]) {
    des3_set2key(ctx, key, true);
    return 0;
}

int mbedtls_des3_crypt_ecb(
    mbedtls_des3_context* ctx,
    const unsigned char input[8],
    unsigned char output[8]) {
    const uint64_t* sk = des3_subkeys(ctx);
    uint64_t v = des_load(input);
    v = des_crypt(v, &sk[0]);
    v = des_crypt(v, &sk[16]);
    v = des_crypt(v, &sk[32]);
    des_store(v, output);
    return 0;
}

int mbedtls_des3_crypt_cbc(
    mbedtls_des3_context* ctx,
    int mode,
    size_t length,
    unsigned char iv[8],
    const unsigned char* input,
    unsigned char* output) {
    if(length % 8) return MBEDTLS_ERR_DES_INVALID_INPUT_LENGTH;

    uint8_t block[8];
    for(size_t off = 0; off < length; off += 8) {
        if(mode == MBEDTLS_DES_ENCRYPT) {
            for(unsigned i = 0; i < 8; i++)
                block[i] = input[off + i] ^ iv[i];
            mbedtls_des3_crypt_ecb(ctx, block, output + off);
            memcpy(iv, output + off, 8);
        } else {
            uint8_t next_iv[8];
            memcpy(next_iv, input + off, 8);
            mbedtls_des3_crypt_ecb(ctx, input + off, block);
            for(unsigned i = 0; i < 8; i++)
                output[off + i] = block[i] ^ iv[i];
            memcpy(iv, next_iv, 8);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ SHA-1 */

static uint32_t sha1_rol(uint32_t v, unsigned n) {
    return (v << n) | (v >> (32 - n));
}

static void sha1_block(uint32_t h[5], const uint8_t block[64]) {
    uint32_t w[16];
    for(unsigned i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[4 * i] << 24) | ((uint32_t)block[4 * i + 1] << 16) |
               ((uint32_t)block[4 * i + 2] << 8) | block[4 * i + 3];
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for(unsigned i = 0; i < 80; i++) {
        if(i >= 16) {
            w[i & 15] =
                sha1_rol(w[(i + 13) & 15] ^ w[(i + 8) & 15] ^ w[(i + 2) & 15] ^ w[i & 15], 1);
        }
        uint32_t f, k;
        if(i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5a827999;
        } else if(i < 40) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1;
        } else if(i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdc;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6;
        }
        uint32_t t = sha1_rol(a, 5) + f + e + k + w[i & 15];
        e = d;
        d = c;
        c = sha1_rol(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

int mbedtls_sha1(const unsigned char* input, size_t ilen, unsigned char output[20]) {
    uint32_t h[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    uint8_t block[64];
    size_t off = 0;
    for(; off + 64 <= ilen; off += 64)
        sha1_block(h, input + off);

    size_t rest = ilen - off;
    memset(block, 0, sizeof(block));
    memcpy(block, input + off, rest);
    block[rest] = 0x80;
    if(rest >= 56) {
        sha1_block(h, block);
        memset(block, 0, sizeof(block));
    }
    uint64_t bits = (uint64_t)ilen * 8;
    for(unsigned i = 0; i < 8; i++)
        block[63 - i] = (uint8_t)(bits >> (8 * i));
    sha1_block(h, block);

    for(unsigned i = 0; i < 5; i++) {
        output[4 * i] = h[i] >> 24;
        output[4 * i + 1] = h[i] >> 16;
        output[4 * i + 2] = h[i] >> 8;
        output[4 * i + 3] = h[i];
    }
    return 0;
}
