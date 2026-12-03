#include "../encoder_plugin.h"
#include "psa_2button.h"
#include "common.h"

#include "../blocks/const.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/custom_btn_i.h"

#include <string.h>

/*
 * PSA 2-Button - two-button Valeo flip key (Citroen / Peugeot), 433.92 MHz OOK.
 * Ported from KAT (github.com/KaraZajac/KAT, src/protocols/psa_two_button.rs and the older-code.
 */

#define TAG "PSA2ButtonProtocol"

#define PSA_2BTN_TE           207U
#define PSA_2BTN_FRAME_BITS   76U
#define PSA_2BTN_WHOLE_HALVES (2U + 2U * PSA_2BTN_FRAME_BITS) // 154
#define PSA_2BTN_END_MIN      2000U
#define PSA_2BTN_END_MAX      3300U

/* Transmit: the pause before a frame, the closing carrier, the wake-up carrier, copies per press. */
#define PSA_2BTN_PAUSE_US  6900U
#define PSA_2BTN_END_US    2500U
#define PSA_2BTN_LEADIN_US 78000U
#define PSA_2BTN_TX_COPIES 3U

/* Burst reader buffers: a frame is ~154 half bits, i.e. up to ~155 merged pulses. */
#define PSA_2BTN_MAX_PULSES      220U
#define PSA_2BTN_MAX_HALVES      176U
#define PSA_2BTN_UPLOAD_CAPACITY 512U

static const SubGhzBlockConst subghz_protocol_psa_2button_const = {
    .te_short = PSA_2BTN_TE,
    .te_long = 2U * PSA_2BTN_TE,
    .te_delta = PSA_2BTN_TE / 2U,
    .min_count_bit_for_found = PSA_2BTN_FRAME_BITS,
};

// ============================================================================
// OLDER-CODE BLOCK CIPHER (ported from KAT src/protocols/psa.rs)
// ============================================================================

/*
 * The 16-byte table KAT ships for the PSA 2-Button family (recovered by differential cryptanalysis
 * of one key's presses; its first four bytes fold into that key's constants and read as zero). A
 * different key family may use a different table; then the cipher does not verify and the decoder
 * falls back to reporting/replaying the raw code.
 */
static const uint8_t psa_2btn_table[16] = {
    0x00,
    0x00,
    0x00,
    0x00,
    0x2D,
    0x55,
    0x3A,
    0xCB,
    0x67,
    0x84,
    0xDC,
    0x09,
    0x81,
    0x6B,
    0x4B,
    0xBB,
};

static void psa_2btn_u64_to_be(uint64_t v, uint8_t out[8]) {
    for(size_t i = 0; i < 8; i++) {
        out[i] = (uint8_t)((v >> ((7U - i) * 8U)) & 0xFFU);
    }
}

static uint64_t psa_2btn_be_to_u64(const uint8_t in[8]) {
    uint64_t v = 0;
    for(size_t i = 0; i < 8; i++) {
        v = (v << 8U) | in[i];
    }
    return v;
}

/* The byte rotation a round applies: the number of 1-bits over the eight bytes, a multiple of
 * eight mapped to one. */
static uint32_t psa_2btn_rotation(const uint8_t t[8]) {
    uint32_t bits = 0;
    for(size_t i = 0; i < 8; i++) {
        bits += (uint32_t)__builtin_popcount((unsigned int)t[i]);
    }
    uint8_t b = (uint8_t)bits;
    return (b & 7U) == 0U ? 1U : (uint32_t)b;
}

/* One round's intermediate vector (before the rotation). ki are the four key-table indices. */
static void psa_2btn_mix(const uint8_t b[8], const size_t ki[4], uint8_t out[8]) {
    out[0] = (uint8_t)(b[0] ^ b[2] ^ psa_2btn_table[ki[0]]);
    out[1] = (uint8_t)(b[1] ^ b[3] ^ psa_2btn_table[ki[1]]);
    out[2] = b[0];
    out[3] = b[1];
    out[4] = (uint8_t)(b[4] ^ b[6] ^ psa_2btn_table[ki[2]]);
    out[5] = (uint8_t)(b[5] ^ b[7] ^ psa_2btn_table[ki[3]]);
    out[6] = b[4];
    out[7] = b[5];
}

/* The four key-table indices round r uses (12,13,14,15 then down to 0,1,2,3). */
static void psa_2btn_key_indices(size_t r, size_t ki[4]) {
    size_t base = 12U - 4U * r;
    ki[0] = base;
    ki[1] = base + 1U;
    ki[2] = base + 2U;
    ki[3] = base + 3U;
}

/* Decipher the 8-byte block: four rounds, each a mix then a data-dependent rotation (last round
 * omits the rotation). */
static void psa_2btn_decrypt(const uint8_t block[8], uint8_t out[8]) {
    uint8_t b[8];
    memcpy(b, block, 8);
    for(size_t r = 0; r < 4; r++) {
        size_t ki[4];
        psa_2btn_key_indices(r, ki);
        uint8_t t[8];
        psa_2btn_mix(b, ki, t);
        if(r < 3) {
            uint32_t rot = psa_2btn_rotation(t);
            for(size_t i = 0; i < 8; i++) {
                b[i] = t[(i + rot) % 8U];
            }
        } else {
            memcpy(b, t, 8);
        }
    }
    memcpy(out, b, 8);
}

/* Encipher a plaintext block (the inverse of psa_2btn_decrypt). */
static void psa_2btn_encrypt(const uint8_t pt[8], uint8_t out[8]) {
    uint8_t b[8];
    memcpy(b, pt, 8);
    for(int rr = 3; rr >= 0; rr--) {
        size_t r = (size_t)rr;
        uint8_t t[8];
        if(r < 3) {
            uint32_t rot = psa_2btn_rotation(b);
            for(size_t i = 0; i < 8; i++) {
                t[(i + rot) % 8U] = b[i];
            }
        } else {
            memcpy(t, b, 8);
        }
        size_t ki[4];
        psa_2btn_key_indices(r, ki);
        b[0] = t[2];
        b[1] = t[3];
        b[2] = (uint8_t)(t[0] ^ t[2] ^ psa_2btn_table[ki[0]]);
        b[3] = (uint8_t)(t[1] ^ t[3] ^ psa_2btn_table[ki[1]]);
        b[4] = t[6];
        b[5] = t[7];
        b[6] = (uint8_t)(t[4] ^ t[6] ^ psa_2btn_table[ki[2]]);
        b[7] = (uint8_t)(t[5] ^ t[7] ^ psa_2btn_table[ki[3]]);
    }
    memcpy(out, b, 8);
}

/* The two equal check bytes the deciphered block carries (bytes 6 and 7): a function of the 8-bit
 * sum of the other six plaintext bytes. When the term lands on zero the byte is sent as 0xFF. */
static uint8_t psa_2btn_check_byte(const uint8_t pt[8]) {
    uint8_t sum = 0;
    for(size_t i = 0; i < 6; i++) {
        sum = (uint8_t)(sum + pt[i]);
    }
    uint8_t h =
        (uint8_t)(((uint8_t)(pt[3] << 3)) ^ (uint8_t)(((uint8_t)(0U - (sum >> 2))) & 0x3FU));
    return h == 0U ? 0xFFU : h;
}

/* Decipher the code; on a verified block return true and the 16-bit counter. */
static bool psa_2btn_cipher_decode(uint64_t code, uint16_t* counter_out) {
    uint8_t block[8];
    psa_2btn_u64_to_be(code, block);
    uint8_t pt[8];
    psa_2btn_decrypt(block, pt);
    uint16_t counter = (uint16_t)(((uint16_t)pt[2] << 8U) | pt[3]);
    if(pt[6] == pt[7] && pt[6] == psa_2btn_check_byte(pt)) {
        if(counter_out) *counter_out = counter;
        return true;
    }
    return false;
}

/* The 64-bit code of the next press (counter + 1), keeping this remote's constant bytes and a fresh
 * check byte. Returns false if the current code does not decipher under the table. */
static bool psa_2btn_cipher_next_code(uint64_t code, uint64_t* next_out) {
    uint8_t block[8];
    psa_2btn_u64_to_be(code, block);
    uint8_t pt[8];
    psa_2btn_decrypt(block, pt);
    if(!(pt[6] == pt[7] && pt[6] == psa_2btn_check_byte(pt))) {
        return false;
    }
    uint16_t next = (uint16_t)((((uint16_t)pt[2] << 8U) | pt[3]) + 1U);
    pt[2] = (uint8_t)(next >> 8U);
    pt[3] = (uint8_t)(next & 0xFFU);
    pt[6] = psa_2btn_check_byte(pt);
    pt[7] = pt[6];
    uint8_t ct[8];
    psa_2btn_encrypt(pt, ct);
    if(next_out) *next_out = psa_2btn_be_to_u64(ct);
    return true;
}

static const char* psa_2btn_get_button_name(uint8_t code) {
    switch(code & 0x0FU) {
    case 0xC:
        return "Unlock";
    case 0x3:
        return "Lock";
    default:
        return "Unknown";
    }
}

// ============================================================================
// STRUCTS AND REGISTRATION
// ============================================================================

struct SubGhzProtocolDecoderPsa2Btn {
    SubGhzProtocolDecoderBase base;
    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    // Skewed burst reader: the pulses of the burst in progress.
    uint16_t pulse_dur[PSA_2BTN_MAX_PULSES];
    uint8_t pulse_lvl[PSA_2BTN_MAX_PULSES];
    uint16_t pulse_count;
    int8_t lead; // level before the burst (-1 none)
    int8_t before; // level of the last pulse that was not part of a burst (-1 none)

    uint8_t serial; // 8-bit header id (0xCE on the recorded key)
    uint8_t btn; // button nibble
    uint16_t cnt; // deciphered counter (valid when crc_valid)
    bool crc_valid; // the cipher verified the block
};

struct SubGhzProtocolEncoderPsa2Btn {
    SubGhzProtocolEncoderBase base;
    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;

    uint64_t code;
    uint8_t serial;
    uint8_t btn;
    uint16_t cnt;
    bool crc_valid;
};

SUBGHZ_ASSERT_ENCODER_COMMON_LAYOUT(SubGhzProtocolEncoderPsa2Btn);

static uint8_t subghz_protocol_decoder_psa_2button_get_hash_data(void* context);

const SubGhzProtocolDecoder subghz_protocol_psa_2button_decoder = {
    .alloc = subghz_protocol_decoder_psa_2button_alloc,
    .free = subghz_protocol_decoder_common_free,
    .feed = subghz_protocol_decoder_psa_2button_feed,
    .reset = subghz_protocol_decoder_psa_2button_reset,
    .get_hash_data = subghz_protocol_decoder_psa_2button_get_hash_data,
    .serialize = subghz_protocol_decoder_psa_2button_serialize,
    .deserialize = subghz_protocol_decoder_psa_2button_deserialize,
    .get_string = subghz_protocol_decoder_psa_2button_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_psa_2button_encoder = {
    .alloc = subghz_protocol_encoder_psa_2button_alloc,
    .free = subghz_protocol_encoder_common_free,
    .deserialize = subghz_protocol_encoder_psa_2button_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_psa_2button = {
    .name = SUBGHZ_PROTOCOL_PSA_2BUTTON_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_315 | SubGhzProtocolFlag_AM |
            SubGhzProtocolFlag_Decodable | SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save |
            SubGhzProtocolFlag_Send,
    .decoder = &subghz_protocol_psa_2button_decoder,
    .encoder = &subghz_protocol_psa_2button_encoder,
};

// ============================================================================
// ENCODER
// ============================================================================

void* subghz_protocol_encoder_psa_2button_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolEncoderPsa2Btn* instance = malloc(sizeof(SubGhzProtocolEncoderPsa2Btn));

    instance->base.protocol = &subghz_protocol_psa_2button;
    instance->generic.protocol_name = instance->base.protocol->name;

    instance->encoder.repeat = 1;
    instance->encoder.size_upload = PSA_2BTN_UPLOAD_CAPACITY;
    instance->encoder.upload = malloc(instance->encoder.size_upload * sizeof(LevelDuration));
    instance->encoder.is_running = false;
    instance->encoder.front = 0;

    instance->code = 0;
    instance->serial = 0;
    instance->btn = 0;
    instance->cnt = 0;
    instance->crc_valid = false;

    return instance;
}

static size_t psa_2btn_emit(LevelDuration* up, size_t i, size_t cap, bool level, uint32_t us) {
    if(i > 0 && level_duration_get_level(up[i - 1]) == level) {
        uint32_t prev = level_duration_get_duration(up[i - 1]);
        up[i - 1] = level_duration_make(level, prev + us);
        return i;
    }
    if(i < cap) up[i++] = level_duration_make(level, us);
    return i;
}

/* One frame: the pause, the half bit of carrier, the 76 Manchester bits (header, button, code;
 * carrier-then-pause is a 1), the 2.5 ms closing carrier. */
static size_t
    psa_2btn_emit_frame(LevelDuration* up, size_t index, size_t cap, uint16_t extra, uint64_t code) {
    index = psa_2btn_emit(up, index, cap, false, PSA_2BTN_PAUSE_US);
    index = psa_2btn_emit(up, index, cap, true, PSA_2BTN_TE);
    for(int i = 11; i >= 0; i--) {
        bool bit = ((extra >> i) & 1U) != 0U;
        index = psa_2btn_emit(up, index, cap, bit, PSA_2BTN_TE);
        index = psa_2btn_emit(up, index, cap, !bit, PSA_2BTN_TE);
    }
    for(int i = 63; i >= 0; i--) {
        bool bit = ((code >> i) & 1U) != 0U;
        index = psa_2btn_emit(up, index, cap, bit, PSA_2BTN_TE);
        index = psa_2btn_emit(up, index, cap, !bit, PSA_2BTN_TE);
    }
    index = psa_2btn_emit(up, index, cap, true, PSA_2BTN_END_US);
    return index;
}

static void
    subghz_protocol_encoder_psa_2button_get_upload(SubGhzProtocolEncoderPsa2Btn* instance) {
    furi_check(instance);
    LevelDuration* up = instance->encoder.upload;
    uint16_t extra = (uint16_t)(((uint16_t)instance->serial << 4U) | (instance->btn & 0x0FU));

    size_t index = 0;
    index = psa_2btn_emit(up, index, PSA_2BTN_UPLOAD_CAPACITY, true, PSA_2BTN_LEADIN_US);
    for(uint32_t copy = 0; copy < PSA_2BTN_TX_COPIES; copy++) {
        index = psa_2btn_emit_frame(up, index, PSA_2BTN_UPLOAD_CAPACITY, extra, instance->code);
    }

    instance->encoder.size_upload = index;
    instance->encoder.front = 0;

    FURI_LOG_I(
        TAG,
        "Upload: id=0x%02X btn=0x%X code=0x%016llX cnt=0x%04X, %zu elements",
        instance->serial,
        instance->btn,
        (unsigned long long)instance->code,
        instance->cnt,
        instance->encoder.size_upload);
}

SUBGHZ_EXTERNAL_ENCODER(psa_2button)(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolEncoderPsa2Btn* instance = context;
    SubGhzProtocolStatus ret = SubGhzProtocolStatusError;

    instance->encoder.is_running = false;
    instance->encoder.front = 0;

    do {
        ret = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic,
            flipper_format,
            subghz_protocol_psa_2button_const.min_count_bit_for_found);
        if(ret != SubGhzProtocolStatusOk) {
            break;
        }

        uint64_t code = instance->generic.data;
        uint8_t serial = (uint8_t)(instance->generic.serial & 0xFFU);
        uint8_t btn = (uint8_t)(instance->generic.btn & 0x0FU);

        // Next code when the frame deciphers under the table; otherwise replay the capture.
        uint16_t counter = 0;
        uint64_t next = 0;
        bool deciphered = psa_2btn_cipher_decode(code, &counter);
        if(deciphered && psa_2btn_cipher_next_code(code, &next)) {
            code = next;
            counter = (uint16_t)(counter + 1U);
            instance->crc_valid = true;
        } else {
            instance->crc_valid = false;
        }

        instance->code = code;
        instance->serial = serial;
        instance->btn = btn;
        instance->cnt = counter;

        instance->generic.data = code;
        instance->generic.data_count_bit = PSA_2BTN_FRAME_BITS;
        instance->generic.serial = serial;
        instance->generic.btn = btn;
        instance->generic.cnt = counter;

        // Persist the advanced code so repeated sends keep rolling.
        if(instance->crc_valid) {
            uint8_t key_bytes[8];
            psa_2btn_u64_to_be(code, key_bytes);
            flipper_format_rewind(flipper_format);
            flipper_format_insert_or_update_hex(flipper_format, "Key", key_bytes, 8);
            uint32_t cnt_u32 = counter;
            flipper_format_rewind(flipper_format);
            flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &cnt_u32, 1);
        }

        flipper_format_rewind(flipper_format);
        if(!flipper_format_read_uint32(
               flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1)) {
            instance->encoder.repeat = 1;
        }

        subghz_protocol_encoder_psa_2button_get_upload(instance);
        instance->encoder.is_running = true;
        ret = SubGhzProtocolStatusOk;
    } while(false);

    return ret;
}

// ============================================================================
// DECODER - skewed Manchester burst reader (ported from KAT src/protocols/burst.rs)
// ============================================================================

void* subghz_protocol_decoder_psa_2button_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderPsa2Btn* instance = malloc(sizeof(SubGhzProtocolDecoderPsa2Btn));
    instance->base.protocol = &subghz_protocol_psa_2button;
    instance->generic.protocol_name = instance->base.protocol->name;
    instance->pulse_count = 0;
    instance->lead = -1;
    instance->before = -1;
    instance->serial = 0;
    instance->btn = 0;
    instance->cnt = 0;
    instance->crc_valid = false;
    return instance;
}

void subghz_protocol_decoder_psa_2button_reset(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderPsa2Btn* instance = context;
    instance->pulse_count = 0;
    instance->lead = -1;
    instance->before = -1;
}

/* Expand the buffered pulses to half bits with the burst's skew taken out. Returns the number of
 * half bits, or 0 if the burst is not this reader's (wrong speed). The closing level is appended. */
static size_t psa_2btn_count_halves(
    SubGhzProtocolDecoderPsa2Btn* instance,
    bool closing,
    bool halves[PSA_2BTN_MAX_HALVES]) {
    if(instance->pulse_count == 0) return 0;

    int64_t sum_high = 0, sum_low = 0;
    for(uint16_t i = 0; i < instance->pulse_count; i++) {
        if(instance->pulse_lvl[i]) {
            sum_high += instance->pulse_dur[i];
        } else {
            sum_low += instance->pulse_dur[i];
        }
    }
    int64_t skew = (sum_high - sum_low) / (int64_t)instance->pulse_count;
    const int64_t te = (int64_t)PSA_2BTN_TE;

    size_t hn = 0;
    if(instance->lead >= 0 && hn < PSA_2BTN_MAX_HALVES) {
        halves[hn++] = instance->lead != 0;
    }

    int64_t length = 0, counted = 0;
    int64_t sorted_sum[2] = {0, 0};
    int64_t sorted_cnt[2] = {0, 0};
    for(uint16_t i = 0; i < instance->pulse_count; i++) {
        bool level = instance->pulse_lvl[i] != 0;
        int64_t duration = instance->pulse_dur[i];
        int64_t fair = duration + (level ? -skew : skew);
        int64_t units = (fair * 2 < te * 3) ? 1 : 2;
        length += duration;
        counted += units;
        sorted_sum[units - 1] += fair;
        sorted_cnt[units - 1] += 1;
        for(int64_t u = 0; u < units; u++) {
            if(hn < PSA_2BTN_MAX_HALVES) halves[hn++] = level;
        }
    }

    // Another speed: not this reader's burst.
    int64_t diff = length - counted * te;
    if(diff < 0) diff = -diff;
    if(diff * 8 > counted * te) return 0;
    for(int u = 1; u <= 2; u++) {
        int64_t c = sorted_cnt[u - 1];
        if(c >= 3) {
            int64_t d = sorted_sum[u - 1] - c * (int64_t)u * te;
            if(d < 0) d = -d;
            if(d * 4 > c * te) return 0;
        }
    }

    if(hn < PSA_2BTN_MAX_HALVES) halves[hn++] = closing;
    return hn;
}

/* The frame of a burst a long carrier pulse ended. Fills decoded fields; returns true on a valid
 * 76-bit frame. */
static bool psa_2btn_read(SubGhzProtocolDecoderPsa2Btn* instance, bool closing) {
    bool halves[PSA_2BTN_MAX_HALVES];
    size_t n = psa_2btn_count_halves(instance, closing, halves);

    if(!(n == PSA_2BTN_WHOLE_HALVES || n == PSA_2BTN_WHOLE_HALVES + 1U)) return false;
    if(halves[0] || !halves[1]) return false;

    // Manchester bits from half 2: HIGH then LOW is 1, LOW then HIGH is 0; a pair of alike halves
    // is not a bit.
    bool frame[PSA_2BTN_FRAME_BITS];
    for(size_t k = 0; k < PSA_2BTN_FRAME_BITS; k++) {
        bool a = halves[2U + 2U * k];
        bool b = halves[2U + 2U * k + 1U];
        if(a == b) return false;
        frame[k] = a;
    }

    uint16_t extra = 0;
    for(size_t k = 0; k < 12U; k++) {
        extra = (uint16_t)((extra << 1U) | (frame[k] ? 1U : 0U));
    }
    uint64_t code = 0;
    for(size_t k = 12U; k < PSA_2BTN_FRAME_BITS; k++) {
        code = (code << 1U) | (frame[k] ? 1U : 0U);
    }

    uint16_t counter = 0;
    bool crc_valid = psa_2btn_cipher_decode(code, &counter);

    instance->serial = (uint8_t)((extra >> 4U) & 0xFFU);
    instance->btn = (uint8_t)(extra & 0x0FU);
    instance->cnt = crc_valid ? counter : 0U;
    instance->crc_valid = crc_valid;

    instance->generic.data = code;
    instance->generic.data_count_bit = PSA_2BTN_FRAME_BITS;
    instance->generic.serial = instance->serial;
    instance->generic.btn = instance->btn;
    instance->generic.cnt = instance->cnt;

    instance->decoder.decode_data = code;
    instance->decoder.decode_count_bit = PSA_2BTN_FRAME_BITS;
    return true;
}

void subghz_protocol_decoder_psa_2button_feed(void* context, bool level, uint32_t duration) {
    furi_check(context);
    SubGhzProtocolDecoderPsa2Btn* instance = context;

    const uint64_t d = duration;
    const uint64_t te = PSA_2BTN_TE;
    // A pulse outside 0.4 to 2.9 half bits ends the burst (max_units = 2).
    bool ends = (d * 5U < te * 2U) || (d * 10U > te * 29U);

    if(ends) {
        bool report = level && (duration >= PSA_2BTN_END_MIN) && (duration <= PSA_2BTN_END_MAX);
        if(report && psa_2btn_read(instance, level)) {
            if(instance->base.callback) {
                instance->base.callback(&instance->base, instance->base.context);
            }
        }
        instance->pulse_count = 0;
        instance->lead = -1;
        instance->before = level ? 1 : 0;
        return;
    }

    if(instance->pulse_count == 0) {
        instance->lead = (instance->before >= 0) ? instance->before : (level ? 0 : 1);
    }
    if(instance->pulse_count >= PSA_2BTN_MAX_PULSES) {
        // Keep the newest half of the buffer.
        uint16_t keep = PSA_2BTN_MAX_PULSES / 2U;
        uint16_t drop = (uint16_t)(instance->pulse_count - keep);
        memmove(instance->pulse_dur, instance->pulse_dur + drop, keep * sizeof(uint16_t));
        memmove(instance->pulse_lvl, instance->pulse_lvl + drop, keep * sizeof(uint8_t));
        instance->pulse_count = keep;
        instance->lead = -1;
    }
    instance->pulse_dur[instance->pulse_count] =
        (uint16_t)(duration > 0xFFFFU ? 0xFFFFU : duration);
    instance->pulse_lvl[instance->pulse_count] = level ? 1U : 0U;
    instance->pulse_count++;
}

static uint8_t subghz_protocol_decoder_psa_2button_get_hash_data(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderPsa2Btn* instance = context;
    uint8_t hash = 0;
    for(size_t i = 0; i < 8; i++) {
        hash ^= (uint8_t)((instance->generic.data >> (i * 8U)) & 0xFFU);
    }
    hash ^= instance->serial;
    hash ^= instance->btn;
    return hash;
}

SubGhzProtocolStatus subghz_protocol_decoder_psa_2button_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_check(context);
    SubGhzProtocolDecoderPsa2Btn* instance = context;

    instance->generic.serial = instance->serial;
    instance->generic.btn = instance->btn;
    instance->generic.cnt = instance->cnt;

    SubGhzProtocolStatus ret =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }

    uint32_t serial_u32 = instance->serial;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Serial", &serial_u32, 1);
    uint32_t btn_u32 = instance->btn;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Btn", &btn_u32, 1);
    uint32_t cnt_u32 = instance->cnt;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &cnt_u32, 1);

    FuriString* display = furi_string_alloc();
    furi_string_printf(
        display,
        "%s - %s",
        instance->generic.protocol_name,
        psa_2btn_get_button_name(instance->btn));
    flipper_format_rewind(flipper_format);
    flipper_format_write_string_cstr(flipper_format, "Disp", furi_string_get_cstr(display));
    furi_string_free(display);

    return ret;
}

SubGhzProtocolStatus
    subghz_protocol_decoder_psa_2button_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolDecoderPsa2Btn* instance = context;
    SubGhzProtocolStatus ret = subghz_block_generic_deserialize_check_count_bit(
        &instance->generic,
        flipper_format,
        subghz_protocol_psa_2button_const.min_count_bit_for_found);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }
    instance->serial = (uint8_t)(instance->generic.serial & 0xFFU);
    instance->btn = (uint8_t)(instance->generic.btn & 0x0FU);
    instance->crc_valid = psa_2btn_cipher_decode(instance->generic.data, &instance->cnt);
    if(!instance->crc_valid) instance->cnt = (uint16_t)instance->generic.cnt;
    return SubGhzProtocolStatusOk;
}

void subghz_protocol_decoder_psa_2button_get_string(void* context, FuriString* output) {
    furi_check(context);
    SubGhzProtocolDecoderPsa2Btn* instance = context;

    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.cnt_is_available = false;
    subghz_block_generic_global.current_btn = instance->btn;
    if(!subghz_custom_btn_has_original()) subghz_custom_btn_set_original(instance->btn);
    subghz_custom_btn_set_max(1);

    uint16_t counter = 0;
    bool crc_valid = psa_2btn_cipher_decode(instance->generic.data, &counter);

    furi_string_cat_printf(
        output,
        "%s %dbit\r\n"
        "Code:%016llX\r\n"
        "Sn:%02X Btn:%X [%s]\r\n",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        (unsigned long long)instance->generic.data,
        instance->serial,
        instance->btn,
        psa_2btn_get_button_name(instance->btn));

    if(crc_valid) {
        furi_string_cat_printf(output, "Cnt:%04X [OK]\r\n", counter);
    } else {
        furi_string_cat_printf(output, "Cnt:? [replay]\r\n");
    }
}
