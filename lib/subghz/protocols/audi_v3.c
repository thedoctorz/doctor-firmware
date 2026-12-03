#include "../encoder_plugin.h"
#include "audi_v3.h"
#include "aes_common.h"
#include "common.h"

#include "../blocks/const.h"
#include "../blocks/custom_btn_i.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"

#include <lib/subghz/types.h>
#include <storage/storage.h>
#include <string.h>
#include <stdio.h>

/*
 * Audi V3 — ported from KAT (github.com/KaraZajac/KAT, src/protocols/audi_v3.rs).
 *
 * Custom half-bit demodulator (not toolbox Manchester): preamble of ≥20 pulses 220..470 µs, then
 * a long (580..980 µs) opens the data window; one long = one bit, two shorts = one bit; bit value
 * is level ? 0 : 1 of the completing pulse. A pulse ≥980 µs ends the frame.
 */

#define TAG "AudiV3Protocol"

#define AUDI_V3_PRE_LO  220U
#define AUDI_V3_PRE_HI  470U
#define AUDI_V3_LONG_LO 580U
#define AUDI_V3_LONG_HI 980U
#define AUDI_V3_GAP     980U
#define AUDI_V3_MIN_PRE 20U

#define AUDI_V3_SHORT_US 383U
#define AUDI_V3_LONG_US  766U

#define AUDI_V3_DATA_BITS  96U
#define AUDI_V3_FRAME_BITS 97U /* BCM2: start bit + 96 */

#define AUDI_V3_BCM2_FLAG       40U
#define AUDI_V3_COUNTER_STEP    3U
#define AUDI_V3_PREAMBLE_PULSES 274U
#define AUDI_V3_TAIL_US         (AUDI_V3_GAP + 1020U)
#define AUDI_V3_UPLOAD_CAPACITY 512U

#define AUDI_V3_MAX_CARS    4U
#define AUDI_V3_MAX_KEY_IDS 8U
#define AUDI_V3_KEY_LINE    192U

static const SubGhzBlockConst subghz_protocol_audi_v3_const = {
    .te_short = AUDI_V3_SHORT_US,
    .te_long = AUDI_V3_LONG_US,
    .te_delta = 180,
    .min_count_bit_for_found = AUDI_V3_DATA_BITS,
};

typedef enum {
    AudiV3DecoderStepReset = 0,
    AudiV3DecoderStepPreamble,
    AudiV3DecoderStepData,
} AudiV3DecoderStep;

struct SubGhzProtocolDecoderAudiV3 {
    SubGhzProtocolDecoderBase base;
    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    AudiV3DecoderStep step;
    uint16_t preamble;
    bool half;
    uint8_t bits[AUDI_V3_FRAME_BITS];
    uint8_t nbits;

    uint8_t btn;
    uint32_t cnt; /* 24-bit classic / low 24 of BCM2 */
    uint8_t chk;
    bool bcm2;
    bool encoder_capable; /* BCM2 + matching car key loaded */
};

struct SubGhzProtocolEncoderAudiV3 {
    SubGhzProtocolEncoderBase base;
    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;

    uint64_t data;
    uint8_t btn;
    uint32_t cnt;
    uint8_t chk;
    bool bcm2;
    bool rolling; /* true: rebuild next BCM2 press; false: replay classic/captured */
};

SUBGHZ_ASSERT_ENCODER_COMMON_LAYOUT(SubGhzProtocolEncoderAudiV3);

// ============================================================================
// FRAME MATH
// ============================================================================

static void audi_v3_u64_to_be(uint64_t v, uint8_t out[8]) {
    for(size_t i = 0; i < 8; i++) {
        out[i] = (uint8_t)((v >> ((7U - i) * 8U)) & 0xFFU);
    }
}

static uint64_t audi_v3_be_to_u64(const uint8_t in[8]) {
    uint64_t v = 0;
    for(size_t i = 0; i < 8; i++) {
        v = (v << 8U) | in[i];
    }
    return v;
}

static void audi_v3_pack(uint64_t data, uint32_t counter, uint8_t chk, uint8_t out[12]) {
    audi_v3_u64_to_be(data, out);
    out[8] = (uint8_t)((counter >> 16) & 0xFFU);
    out[9] = (uint8_t)((counter >> 8) & 0xFFU);
    out[10] = (uint8_t)(counter & 0xFFU);
    out[11] = chk;
}

static bool audi_v3_bcm2_valid(const uint8_t bytes[12]) {
    if((bytes[0] & 0x80U) != 0) return false;
    bool all0 = true, all1 = true;
    for(size_t i = 1; i < 7; i++) {
        if(bytes[i] != 0x00) all0 = false;
        if(bytes[i] != 0xFF) all1 = false;
    }
    if(all0 || all1) return false;
    uint8_t sum = 0;
    for(size_t i = 0; i < 11; i++) {
        sum = (uint8_t)(sum + bytes[i]);
    }
    return sum == bytes[11];
}

static bool audi_v3_bcm2_from_bits(const uint8_t* bits, size_t nbits, uint8_t out[12]) {
    if(nbits != AUDI_V3_FRAME_BITS) return false;
    uint8_t invert = bits[0] & 1U;
    memset(out, 0, 12);
    for(size_t i = 0; i < AUDI_V3_DATA_BITS; i++) {
        uint8_t bit = (uint8_t)((bits[1U + i] ^ invert) & 1U);
        out[i / 8U] = (uint8_t)((out[i / 8U] << 1U) | bit);
    }
    return audi_v3_bcm2_valid(out);
}

static const char* audi_v3_button_name(uint8_t code, bool bcm2) {
    if(bcm2) {
        static const char* const labels[8][4] = {
            {"Unlock, key 1", "Trunk, key 1", "Lock, key 1", "Btn 4, key 1"},
            {"Unlock, key 2", "Trunk, key 2", "Lock, key 2", "Btn 4, key 2"},
            {"Unlock, key 3", "Trunk, key 3", "Lock, key 3", "Btn 4, key 3"},
            {"Unlock, key 4", "Trunk, key 4", "Lock, key 4", "Btn 4, key 4"},
            {"Unlock, key 5", "Trunk, key 5", "Lock, key 5", "Btn 4, key 5"},
            {"Unlock, key 6", "Trunk, key 6", "Lock, key 6", "Btn 4, key 6"},
            {"Unlock, key 7", "Trunk, key 7", "Lock, key 7", "Btn 4, key 7"},
            {"Unlock, key 8", "Trunk, key 8", "Lock, key 8", "Btn 4, key 8"},
        };
        return labels[(code >> 4) & 7U][code & 3U];
    }
    switch(code) {
    case 0x0C:
    case 0x08:
        return "Unlock";
    case 0x0D:
    case 0x0A:
        return "Lock";
    case 0x09:
        return "Trunk";
    case 0x0B:
        return "Btn 4";
    default:
        return "Unknown";
    }
}

static uint8_t audi_v3_map_button(uint8_t requested, uint8_t captured_2bit) {
    switch(requested) {
    case 0x01:
        return 2; /* Lock */
    case 0x02:
        return 0; /* Unlock */
    case 0x04:
        return 1; /* Trunk */
    default:
        return captured_2bit & 3U;
    }
}

static uint8_t audi_v3_get_btn_code(void) {
    switch(subghz_custom_btn_get()) {
    case SUBGHZ_CUSTOM_BTN_UP:
        return 0x01;
    case SUBGHZ_CUSTOM_BTN_OK:
        return 0x02;
    case SUBGHZ_CUSTOM_BTN_DOWN:
        return 0x04;
    default:
        return subghz_custom_btn_get_original();
    }
}

// ============================================================================
// BCM2 KEY FILE + AES MAC (KAT audi_bcm2_keys)
// ============================================================================

typedef struct {
    uint8_t key[16];
    uint8_t car_value[4];
    uint8_t key_ids[AUDI_V3_MAX_KEY_IDS][4];
    uint8_t n_ids;
    bool used;
} AudiV3Bcm2Car;

static void audi_v3_authenticator(
    const uint8_t key[16],
    const uint8_t car_value[4],
    uint32_t counter,
    const uint8_t key_id[4],
    uint8_t button,
    uint8_t mac_out[6]) {
    uint8_t block[16] = {0};
    memcpy(&block[0], car_value, 4);
    block[4] = (uint8_t)((counter >> 24) & 0xFFU);
    block[5] = (uint8_t)((counter >> 16) & 0xFFU);
    block[6] = (uint8_t)((counter >> 8) & 0xFFU);
    block[7] = (uint8_t)(counter & 0xFFU);
    memcpy(&block[8], key_id, 4);
    block[12] = (uint8_t)((button & 3U) | 0x0CU);

    uint8_t rk[176];
    aes_key_expansion(key, rk);
    aes128_encrypt(rk, block);
    memcpy(mac_out, &block[10], 6);
}

static void audi_v3_build_bcm2(
    uint8_t key_num,
    uint8_t status,
    uint8_t button,
    uint32_t counter,
    const uint8_t mac[6],
    uint8_t out[12]) {
    memset(out, 0, 12);
    out[0] = (uint8_t)(((key_num & 7U) << 4) | ((status & 3U) << 2) | (button & 3U));
    memcpy(&out[1], mac, 6);
    out[7] = (uint8_t)((counter >> 24) & 0xFFU);
    out[8] = (uint8_t)((counter >> 16) & 0xFFU);
    out[9] = (uint8_t)((counter >> 8) & 0xFFU);
    out[10] = (uint8_t)(counter & 0xFFU);
    uint8_t sum = 0;
    for(size_t i = 0; i < 11; i++) {
        sum = (uint8_t)(sum + out[i]);
    }
    out[11] = sum;
}

static int audi_v3_hex_nibble(char c) {
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool audi_v3_parse_hex(const char** cursor, uint8_t* out, size_t nbytes) {
    const char* text = *cursor;
    while(*text == ' ' || *text == '\t' || *text == ',')
        text++;
    for(size_t i = 0; i < nbytes; i++) {
        int hi = audi_v3_hex_nibble(text[0]);
        int lo = audi_v3_hex_nibble(text[1]);
        if(hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
        text += 2;
    }
    *cursor = text;
    return true;
}

static bool audi_v3_read_line(File* file, char* buffer, size_t cap) {
    size_t used = 0;
    bool any = false;
    while(used + 1U < cap) {
        char ch = 0;
        if(storage_file_read(file, &ch, 1) != 1) break;
        any = true;
        if(ch == '\n') break;
        if(ch != '\r') buffer[used++] = ch;
    }
    buffer[used] = '\0';
    if(used + 1U >= cap) {
        char ch = 0;
        while(storage_file_read(file, &ch, 1) == 1 && ch != '\n') {
        }
    }
    return any;
}

/* Load up to AUDI_V3_MAX_CARS from the SD key file. Returns the count. */
static size_t audi_v3_load_cars(AudiV3Bcm2Car* cars, size_t cap) {
    memset(cars, 0, sizeof(AudiV3Bcm2Car) * cap);
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    size_t n = 0;
    if(storage_file_open(file, SUBGHZ_AUDI_BCM2_KEYS_FILE, FSAM_READ, FSOM_OPEN_EXISTING)) {
        char line[AUDI_V3_KEY_LINE];
        while(n < cap && audi_v3_read_line(file, line, sizeof(line))) {
            const char* cursor = line;
            while(*cursor == ' ' || *cursor == '\t')
                cursor++;
            if(*cursor == '\0' || *cursor == '#') continue;

            char* colon = strchr((char*)cursor, ':');
            if(colon) *colon = '\0';

            AudiV3Bcm2Car car = {0};
            if(!audi_v3_parse_hex(&cursor, car.key, 16)) continue;
            if(!audi_v3_parse_hex(&cursor, car.car_value, 4)) continue;
            while(car.n_ids < AUDI_V3_MAX_KEY_IDS) {
                const char* save = cursor;
                while(*cursor == ' ' || *cursor == '\t' || *cursor == ',')
                    cursor++;
                if(*cursor == '\0') break;
                if(!audi_v3_parse_hex(&cursor, car.key_ids[car.n_ids], 4)) {
                    cursor = save;
                    break;
                }
                car.n_ids++;
            }
            if(car.n_ids == 0) continue;
            car.used = true;
            cars[n++] = car;
        }
        storage_file_close(file);
    }
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
    return n;
}

/* Find a loaded car whose key reproduces bytes' MAC. */
static bool audi_v3_car_for(
    const uint8_t bytes[12],
    const AudiV3Bcm2Car* cars,
    size_t n_cars,
    size_t* car_idx_out,
    uint8_t* key_num_out,
    uint32_t* counter_out) {
    uint8_t key_num = (uint8_t)((bytes[0] >> 4) & 7U);
    uint8_t button = (uint8_t)(bytes[0] & 3U);
    uint32_t counter = ((uint32_t)bytes[7] << 24) | ((uint32_t)bytes[8] << 16) |
                       ((uint32_t)bytes[9] << 8) | bytes[10];
    uint8_t mac[6];
    memcpy(mac, &bytes[1], 6);

    for(size_t i = 0; i < n_cars; i++) {
        if(!cars[i].used || key_num >= cars[i].n_ids) continue;
        uint8_t got[6];
        audi_v3_authenticator(
            cars[i].key, cars[i].car_value, counter, cars[i].key_ids[key_num], button, got);
        if(memcmp(got, mac, 6) == 0) {
            if(car_idx_out) *car_idx_out = i;
            if(key_num_out) *key_num_out = key_num;
            if(counter_out) *counter_out = counter;
            return true;
        }
    }
    return false;
}

static bool audi_v3_has_car_key(const uint8_t bytes[12]) {
    AudiV3Bcm2Car cars[AUDI_V3_MAX_CARS];
    size_t n = audi_v3_load_cars(cars, AUDI_V3_MAX_CARS);
    return audi_v3_car_for(bytes, cars, n, NULL, NULL, NULL);
}

// ============================================================================
// REGISTRATION
// ============================================================================

static uint8_t subghz_protocol_decoder_audi_v3_get_hash_data(void* context);

const SubGhzProtocolDecoder subghz_protocol_audi_v3_decoder = {
    .alloc = subghz_protocol_decoder_audi_v3_alloc,
    .free = subghz_protocol_decoder_common_free,
    .feed = subghz_protocol_decoder_audi_v3_feed,
    .reset = subghz_protocol_decoder_audi_v3_reset,
    .get_hash_data = subghz_protocol_decoder_audi_v3_get_hash_data,
    .serialize = subghz_protocol_decoder_audi_v3_serialize,
    .deserialize = subghz_protocol_decoder_audi_v3_deserialize,
    .get_string = subghz_protocol_decoder_audi_v3_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_audi_v3_encoder = {
    .alloc = subghz_protocol_encoder_audi_v3_alloc,
    .free = subghz_protocol_encoder_common_free,
    .deserialize = subghz_protocol_encoder_audi_v3_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_audi_v3 = {
    .name = SUBGHZ_PROTOCOL_AUDI_V3_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_315 | SubGhzProtocolFlag_AM |
            SubGhzProtocolFlag_FM | SubGhzProtocolFlag_Decodable | SubGhzProtocolFlag_Load |
            SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,
    .decoder = &subghz_protocol_audi_v3_decoder,
    .encoder = &subghz_protocol_audi_v3_encoder,
};

// ============================================================================
// ENCODER
// ============================================================================

void* subghz_protocol_encoder_audi_v3_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolEncoderAudiV3* instance = malloc(sizeof(SubGhzProtocolEncoderAudiV3));
    instance->base.protocol = &subghz_protocol_audi_v3;
    instance->generic.protocol_name = instance->base.protocol->name;
    instance->encoder.repeat = 1;
    instance->encoder.size_upload = AUDI_V3_UPLOAD_CAPACITY;
    instance->encoder.upload = malloc(instance->encoder.size_upload * sizeof(LevelDuration));
    instance->encoder.is_running = false;
    instance->encoder.front = 0;
    return instance;
}

static size_t audi_v3_emit(LevelDuration* up, size_t i, size_t cap, bool level, uint32_t us) {
    if(i > 0 && level_duration_get_level(up[i - 1]) == level) {
        uint32_t prev = level_duration_get_duration(up[i - 1]);
        up[i - 1] = level_duration_make(level, prev + us);
        return i;
    }
    if(i < cap) up[i++] = level_duration_make(level, us);
    return i;
}

static size_t audi_v3_emit_tail(LevelDuration* up, size_t index, size_t cap) {
    return audi_v3_emit(up, index, cap, false, AUDI_V3_TAIL_US);
}

/* Pulses KAT's bcm2_pulses: n_pre shorts, opening long (start bit 0), then 96 data bits. */
static size_t
    audi_v3_emit_bytes(LevelDuration* up, size_t cap, const uint8_t bytes[12], size_t n_pre) {
    bool bits[AUDI_V3_FRAME_BITS];
    bits[0] = false; /* start bit */
    for(size_t bi = 0; bi < AUDI_V3_DATA_BITS; bi++) {
        bits[1U + bi] = ((bytes[bi / 8U] >> (7U - (bi % 8U))) & 1U) != 0;
    }
    bool level0 = !bits[0]; /* opening long's level so bit0 = !level0 */

    size_t index = 0;
    for(size_t k = 0; k < n_pre; k++) {
        bool level = (level0 == (((n_pre - k) % 2U) == 0U));
        index = audi_v3_emit(up, index, cap, level, AUDI_V3_SHORT_US);
    }
    index = audi_v3_emit(up, index, cap, level0, AUDI_V3_LONG_US);
    bool cur = level0;
    for(size_t i = 1; i < AUDI_V3_FRAME_BITS; i++) {
        if(bits[i] == cur) {
            index = audi_v3_emit(up, index, cap, !cur, AUDI_V3_LONG_US);
            cur = !cur;
        } else {
            index = audi_v3_emit(up, index, cap, !cur, AUDI_V3_SHORT_US);
            index = audi_v3_emit(up, index, cap, cur, AUDI_V3_SHORT_US);
        }
    }
    return audi_v3_emit_tail(up, index, cap);
}

/* Classic 96-bit replay: same pulse mapping without a start bit (first data bit from opening long). */
static size_t audi_v3_emit_classic(
    LevelDuration* up,
    size_t cap,
    uint64_t data,
    uint32_t counter,
    uint8_t chk,
    size_t n_pre) {
    uint8_t bytes[12];
    audi_v3_pack(data, counter, chk, bytes);

    bool bits[AUDI_V3_DATA_BITS];
    for(size_t bi = 0; bi < AUDI_V3_DATA_BITS; bi++) {
        bits[bi] = ((bytes[bi / 8U] >> (7U - (bi % 8U))) & 1U) != 0;
    }
    bool level0 = !bits[0];

    size_t index = 0;
    for(size_t k = 0; k < n_pre; k++) {
        bool level = (level0 == (((n_pre - k) % 2U) == 0U));
        index = audi_v3_emit(up, index, cap, level, AUDI_V3_SHORT_US);
    }
    index = audi_v3_emit(up, index, cap, level0, AUDI_V3_LONG_US);
    bool cur = level0;
    for(size_t i = 1; i < AUDI_V3_DATA_BITS; i++) {
        if(bits[i] == cur) {
            index = audi_v3_emit(up, index, cap, !cur, AUDI_V3_LONG_US);
            cur = !cur;
        } else {
            index = audi_v3_emit(up, index, cap, !cur, AUDI_V3_SHORT_US);
            index = audi_v3_emit(up, index, cap, cur, AUDI_V3_SHORT_US);
        }
    }
    return audi_v3_emit_tail(up, index, cap);
}

static void subghz_protocol_encoder_audi_v3_get_upload(SubGhzProtocolEncoderAudiV3* instance) {
    furi_check(instance);
    LevelDuration* up = instance->encoder.upload;
    size_t index;

    if(instance->rolling && instance->bcm2) {
        uint8_t bytes[12];
        audi_v3_pack(instance->data, instance->cnt, instance->chk, bytes);

        AudiV3Bcm2Car cars[AUDI_V3_MAX_CARS];
        size_t n = audi_v3_load_cars(cars, AUDI_V3_MAX_CARS);
        size_t car_i = 0;
        uint8_t key_num = 0;
        uint32_t counter = 0;
        if(!audi_v3_car_for(bytes, cars, n, &car_i, &key_num, &counter)) {
            index =
                audi_v3_emit_bytes(up, AUDI_V3_UPLOAD_CAPACITY, bytes, AUDI_V3_PREAMBLE_PULSES);
        } else {
            uint8_t status = (uint8_t)((bytes[0] >> 2) & 3U);
            uint8_t button = instance->btn & 3U;
            uint32_t next = counter + AUDI_V3_COUNTER_STEP;
            uint8_t mac[6];
            audi_v3_authenticator(
                cars[car_i].key,
                cars[car_i].car_value,
                next,
                cars[car_i].key_ids[key_num],
                button,
                mac);
            uint8_t next_bytes[12];
            audi_v3_build_bcm2(key_num, status, button, next, mac, next_bytes);

            instance->data = audi_v3_be_to_u64(next_bytes);
            instance->cnt = ((uint32_t)next_bytes[8] << 16) | ((uint32_t)next_bytes[9] << 8) |
                            next_bytes[10];
            instance->chk = next_bytes[11];
            instance->btn = next_bytes[0];

            index = audi_v3_emit_bytes(
                up, AUDI_V3_UPLOAD_CAPACITY, next_bytes, AUDI_V3_PREAMBLE_PULSES);
        }
    } else if(instance->bcm2) {
        uint8_t bytes[12];
        audi_v3_pack(instance->data, instance->cnt, instance->chk, bytes);
        index = audi_v3_emit_bytes(up, AUDI_V3_UPLOAD_CAPACITY, bytes, AUDI_V3_PREAMBLE_PULSES);
    } else {
        index = audi_v3_emit_classic(
            up,
            AUDI_V3_UPLOAD_CAPACITY,
            instance->data,
            instance->cnt,
            instance->chk,
            AUDI_V3_PREAMBLE_PULSES);
    }

    instance->encoder.size_upload = index;
    instance->encoder.front = 0;
}

SUBGHZ_EXTERNAL_ENCODER(audi_v3)(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolEncoderAudiV3* instance = context;
    SubGhzProtocolStatus ret = SubGhzProtocolStatusError;

    instance->encoder.is_running = false;
    instance->encoder.front = 0;

    do {
        ret = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic,
            flipper_format,
            subghz_protocol_audi_v3_const.min_count_bit_for_found);
        if(ret != SubGhzProtocolStatusOk) break;

        instance->data = instance->generic.data;
        instance->btn = (uint8_t)(instance->generic.btn & 0xFFU);

        uint32_t cnt = 0, chk = 0, bcm2 = 0;
        flipper_format_rewind(flipper_format);
        if(!flipper_format_read_uint32(flipper_format, "Cnt", &cnt, 1)) {
            cnt = instance->generic.cnt;
        }
        flipper_format_rewind(flipper_format);
        flipper_format_read_uint32(flipper_format, "Chk", &chk, 1);
        flipper_format_rewind(flipper_format);
        flipper_format_read_uint32(flipper_format, "BCM2", &bcm2, 1);

        instance->cnt = cnt & 0xFFFFFFU;
        instance->chk = (uint8_t)(chk & 0xFFU);
        instance->bcm2 = bcm2 != 0;

        if(instance->bcm2) {
            uint8_t bytes[12];
            audi_v3_pack(instance->data, instance->cnt, instance->chk, bytes);
            instance->rolling = audi_v3_has_car_key(bytes);

            uint8_t btn_rf = instance->btn;
            if(!subghz_custom_btn_has_original()) {
                subghz_custom_btn_set_original(btn_rf);
            }
            uint8_t mapped = audi_v3_get_btn_code();
            subghz_block_generic_global_button_override_get(&mapped);
            if(instance->rolling) {
                instance->btn =
                    (uint8_t)((bytes[0] & 0xFCU) | audi_v3_map_button(mapped, bytes[0] & 3U));
            }
        } else {
            instance->rolling = false;
        }

        flipper_format_rewind(flipper_format);
        if(!flipper_format_read_uint32(
               flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1)) {
            instance->encoder.repeat = 1;
        }

        subghz_protocol_encoder_audi_v3_get_upload(instance);

        /* Persist advanced BCM2 frame so repeated sends keep rolling. */
        if(instance->rolling) {
            uint8_t key_bytes[8];
            audi_v3_u64_to_be(instance->data, key_bytes);
            flipper_format_rewind(flipper_format);
            flipper_format_insert_or_update_hex(flipper_format, "Key", key_bytes, 8);
            uint32_t cnt_u32 = instance->cnt;
            flipper_format_rewind(flipper_format);
            flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &cnt_u32, 1);
            uint32_t chk_u32 = instance->chk;
            flipper_format_rewind(flipper_format);
            flipper_format_insert_or_update_uint32(flipper_format, "Chk", &chk_u32, 1);
            uint32_t btn_u32 = instance->btn;
            flipper_format_rewind(flipper_format);
            flipper_format_insert_or_update_uint32(flipper_format, "Btn", &btn_u32, 1);
            instance->generic.data = instance->data;
            instance->generic.btn = instance->btn;
            instance->generic.cnt = instance->cnt;
        }

        instance->encoder.is_running = true;
        ret = SubGhzProtocolStatusOk;
    } while(false);

    return ret;
}

// ============================================================================
// DECODER
// ============================================================================

void* subghz_protocol_decoder_audi_v3_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderAudiV3* instance = malloc(sizeof(SubGhzProtocolDecoderAudiV3));
    instance->base.protocol = &subghz_protocol_audi_v3;
    instance->generic.protocol_name = instance->base.protocol->name;
    instance->step = AudiV3DecoderStepReset;
    instance->preamble = 0;
    instance->half = false;
    instance->nbits = 0;
    memset(instance->bits, 0, sizeof(instance->bits));
    return instance;
}

void subghz_protocol_decoder_audi_v3_reset(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderAudiV3* instance = context;
    instance->step = AudiV3DecoderStepReset;
    instance->preamble = 0;
    instance->half = false;
    instance->nbits = 0;
}

static void audi_v3_append(SubGhzProtocolDecoderAudiV3* instance, bool level) {
    if(instance->nbits < AUDI_V3_FRAME_BITS) {
        instance->bits[instance->nbits] = level ? 0U : 1U; /* bit = !level */
        instance->nbits++;
    }
}

static bool audi_v3_process(SubGhzProtocolDecoderAudiV3* instance, bool have_gap, bool gap_level) {
    uint8_t tmp[AUDI_V3_FRAME_BITS];
    size_t n = instance->nbits;
    memcpy(tmp, instance->bits, n);
    if(n == AUDI_V3_DATA_BITS && have_gap) {
        tmp[n++] = gap_level ? 0U : 1U;
    }

    uint8_t bcm2_bytes[12];
    if(audi_v3_bcm2_from_bits(tmp, n, bcm2_bytes)) {
        uint64_t data = audi_v3_be_to_u64(bcm2_bytes);
        uint32_t counter = ((uint32_t)bcm2_bytes[8] << 16) | ((uint32_t)bcm2_bytes[9] << 8) |
                           bcm2_bytes[10];
        instance->generic.data = data;
        instance->generic.data_count_bit = AUDI_V3_DATA_BITS;
        instance->btn = bcm2_bytes[0];
        instance->cnt = counter;
        instance->chk = bcm2_bytes[11];
        instance->bcm2 = true;
        instance->encoder_capable = audi_v3_has_car_key(bcm2_bytes);
        instance->generic.btn = instance->btn;
        instance->generic.cnt = instance->cnt;
        instance->generic.serial = 0;
        instance->decoder.decode_data = data;
        instance->decoder.decode_count_bit = AUDI_V3_DATA_BITS;
        return true;
    }

    if(instance->nbits < AUDI_V3_DATA_BITS) return false;

    uint64_t acc = 0;
    for(size_t i = 0; i < 8; i++) {
        acc = (acc << 1) | (instance->bits[i] & 1U);
    }
    uint8_t button = (uint8_t)acc;
    uint64_t hop = 0;
    for(size_t i = 8; i < 64; i++) {
        hop = (hop << 1) | (instance->bits[i] & 1U);
    }
    uint32_t counter = 0;
    for(size_t i = 64; i < 88; i++) {
        counter = (counter << 1) | (instance->bits[i] & 1U);
    }
    uint8_t chk = 0;
    for(size_t i = 88; i < 96; i++) {
        chk = (uint8_t)((chk << 1) | (instance->bits[i] & 1U));
    }

    if(hop == 0 || hop == 0x00FFFFFFFFFFFFFFULL) return false;
    if(button != 0x0C && button != 0x0D) return false;

    instance->generic.data = ((uint64_t)button << 56) | hop;
    instance->generic.data_count_bit = AUDI_V3_DATA_BITS;
    instance->btn = button;
    instance->cnt = counter & 0xFFFFFFU;
    instance->chk = chk;
    instance->bcm2 = false;
    instance->encoder_capable = false; /* classic hop is encrypted — replay only */
    instance->generic.btn = button;
    instance->generic.cnt = instance->cnt;
    instance->generic.serial = 0;
    instance->decoder.decode_data = instance->generic.data;
    instance->decoder.decode_count_bit = AUDI_V3_DATA_BITS;
    return true;
}

void subghz_protocol_decoder_audi_v3_feed(void* context, bool level, uint32_t duration) {
    furi_check(context);
    SubGhzProtocolDecoderAudiV3* instance = context;

    bool in_pre = (duration >= AUDI_V3_PRE_LO) && (duration <= AUDI_V3_PRE_HI);
    bool is_long = (duration >= AUDI_V3_LONG_LO) && (duration <= AUDI_V3_LONG_HI);
    bool is_short = duration < AUDI_V3_LONG_LO;

    switch(instance->step) {
    case AudiV3DecoderStepReset:
        if(in_pre) {
            instance->preamble = 1;
            instance->step = AudiV3DecoderStepPreamble;
        }
        break;

    case AudiV3DecoderStepPreamble:
        if(in_pre) {
            if(instance->preamble < 0xFFFF) instance->preamble++;
        } else if(is_long && instance->preamble >= AUDI_V3_MIN_PRE) {
            instance->step = AudiV3DecoderStepData;
            instance->nbits = 0;
            audi_v3_append(instance, level);
            instance->half = false;
        } else {
            instance->preamble = 0;
            instance->nbits = 0;
            instance->half = false;
            instance->step = AudiV3DecoderStepReset;
        }
        break;

    case AudiV3DecoderStepData:
        if(duration >= AUDI_V3_GAP) {
            if(audi_v3_process(instance, true, level)) {
                if(instance->base.callback) {
                    instance->base.callback(&instance->base, instance->base.context);
                }
            }
            instance->preamble = 0;
            instance->nbits = 0;
            instance->half = false;
            instance->step = AudiV3DecoderStepReset;
            return;
        }
        if(is_long) {
            if(instance->half) {
                if(audi_v3_process(instance, false, false)) {
                    if(instance->base.callback) {
                        instance->base.callback(&instance->base, instance->base.context);
                    }
                }
                instance->preamble = 0;
                instance->nbits = 0;
                instance->half = false;
                instance->step = AudiV3DecoderStepReset;
                return;
            }
            audi_v3_append(instance, level);
        } else if(is_short) {
            if(instance->half) {
                audi_v3_append(instance, level);
                instance->half = false;
            } else {
                instance->half = true;
            }
        }
        if(instance->nbits >= AUDI_V3_FRAME_BITS) {
            if(audi_v3_process(instance, false, false)) {
                if(instance->base.callback) {
                    instance->base.callback(&instance->base, instance->base.context);
                }
            }
            instance->preamble = 0;
            instance->nbits = 0;
            instance->half = false;
            instance->step = AudiV3DecoderStepReset;
        }
        break;
    }
}

static uint8_t subghz_protocol_decoder_audi_v3_get_hash_data(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderAudiV3* instance = context;
    uint8_t hash = instance->btn ^ instance->chk;
    for(size_t i = 0; i < 8; i++) {
        hash ^= (uint8_t)((instance->generic.data >> (i * 8U)) & 0xFFU);
    }
    hash ^= (uint8_t)(instance->cnt & 0xFFU);
    return hash;
}

SubGhzProtocolStatus subghz_protocol_decoder_audi_v3_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_check(context);
    SubGhzProtocolDecoderAudiV3* instance = context;

    instance->generic.btn = instance->btn;
    instance->generic.cnt = instance->cnt;

    SubGhzProtocolStatus ret =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);
    if(ret != SubGhzProtocolStatusOk) return ret;

    uint32_t btn_u32 = instance->btn;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Btn", &btn_u32, 1);
    uint32_t cnt_u32 = instance->cnt;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &cnt_u32, 1);
    uint32_t chk_u32 = instance->chk;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Chk", &chk_u32, 1);
    uint32_t bcm2_u32 = instance->bcm2 ? 1U : 0U;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "BCM2", &bcm2_u32, 1);
    if(!instance->bcm2) {
        uint8_t frame[12];
        audi_v3_pack(instance->generic.data, instance->cnt, instance->chk, frame);
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_hex(flipper_format, "Data", frame, sizeof(frame));
    }

    FuriString* display = furi_string_alloc();
    furi_string_printf(
        display,
        "%s - %s",
        instance->generic.protocol_name,
        audi_v3_button_name(instance->btn, instance->bcm2));
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_string_cstr(
        flipper_format, "Disp", furi_string_get_cstr(display));
    furi_string_free(display);

    return ret;
}

SubGhzProtocolStatus
    subghz_protocol_decoder_audi_v3_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolDecoderAudiV3* instance = context;
    SubGhzProtocolStatus ret = subghz_block_generic_deserialize_check_count_bit(
        &instance->generic, flipper_format, subghz_protocol_audi_v3_const.min_count_bit_for_found);
    if(ret != SubGhzProtocolStatusOk) return ret;

    instance->btn = (uint8_t)instance->generic.btn;
    uint32_t cnt = 0, chk = 0, bcm2 = 0;
    flipper_format_rewind(flipper_format);
    if(flipper_format_read_uint32(flipper_format, "Cnt", &cnt, 1)) {
        instance->cnt = cnt & 0xFFFFFFU;
    } else {
        instance->cnt = instance->generic.cnt & 0xFFFFFFU;
    }
    flipper_format_rewind(flipper_format);
    if(flipper_format_read_uint32(flipper_format, "Chk", &chk, 1)) {
        instance->chk = (uint8_t)chk;
    }
    flipper_format_rewind(flipper_format);
    if(flipper_format_read_uint32(flipper_format, "BCM2", &bcm2, 1)) {
        instance->bcm2 = bcm2 != 0;
    } else {
        uint8_t bytes[12];
        audi_v3_pack(instance->generic.data, instance->cnt, instance->chk, bytes);
        instance->bcm2 = audi_v3_bcm2_valid(bytes) && bytes[0] != 0x0C && bytes[0] != 0x0D;
    }
    if(instance->bcm2) {
        uint8_t bytes[12];
        audi_v3_pack(instance->generic.data, instance->cnt, instance->chk, bytes);
        instance->encoder_capable = audi_v3_has_car_key(bytes);
    } else {
        instance->encoder_capable = false;
    }
    return SubGhzProtocolStatusOk;
}

void subghz_protocol_decoder_audi_v3_get_string(void* context, FuriString* output) {
    furi_check(context);
    SubGhzProtocolDecoderAudiV3* instance = context;

    if(instance->bcm2 && instance->encoder_capable) {
        subghz_block_generic_global.btn_is_available = true;
        subghz_block_generic_global.cnt_is_available = true;
        subghz_block_generic_global.btn_length_bit = 2;
        subghz_block_generic_global.cnt_length_bit = 24;
        subghz_block_generic_global.current_btn = instance->btn & 3U;
        subghz_block_generic_global.current_cnt = instance->cnt;
        if(!subghz_custom_btn_has_original()) {
            subghz_custom_btn_set_original(instance->btn);
        }
        subghz_custom_btn_set_max(3);
    } else {
        subghz_block_generic_global.btn_is_available = false;
        subghz_block_generic_global.cnt_is_available = false;
    }

    furi_string_cat_printf(
        output,
        "%s %dbit\r\n"
        "Key:%016llX\r\n"
        "Btn:%02X [%s]%s\r\n"
        "Cnt:%06lX Chk:%02X\r\n"
        "%s\r\n",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        (unsigned long long)instance->generic.data,
        instance->btn,
        audi_v3_button_name(instance->btn, instance->bcm2),
        instance->bcm2 ? " BCM2" : "",
        (unsigned long)instance->cnt,
        instance->chk,
        instance->bcm2 ? (instance->encoder_capable ? "[key]" : "[need key]") : "[replay]");
}
