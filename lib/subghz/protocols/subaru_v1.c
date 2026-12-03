#include "../encoder_plugin.h"
#include "subaru_v1.h"
#include "common.h"

#include "../blocks/const.h"
#include "../blocks/custom_btn_i.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"

/*
 * Subaru V1 - US 2012-2019 remote-head key (FCC ID CWTWB1U811 family), 315 MHz.
 * Ported from KAT (github.com/KaraZajac/KAT, src/protocols/subaru_v1.rs).
 */

#define TAG "SubaruV1Protocol"

#define SUBARU_V1_TE_HALF      122U
#define SUBARU_V1_TE_PREAMBLE  244U
#define SUBARU_V1_PRE_MIN      185U
#define SUBARU_V1_PRE_MAX      305U
#define SUBARU_V1_HALF_MIN     45U
#define SUBARU_V1_HALF_MAX     185U
#define SUBARU_V1_GAP_US       1340U
#define SUBARU_V1_PREAMBLE_MIN 20U

#define SUBARU_V1_FRAME_BITS   57U
#define SUBARU_V1_HALVES       (2U * SUBARU_V1_FRAME_BITS)
#define SUBARU_V1_DATA_BITS    56U
#define SUBARU_V1_COUNTER_MASK 0xFFFFFUL

#define SUBARU_V1_PRE_FIRST       527U
#define SUBARU_V1_PRE_REPEAT      63U
#define SUBARU_V1_COPIES          3U
/* preamble 527 + 63 + 63, at most 114 frame entries/copy, one trailing gap/copy. */
#define SUBARU_V1_UPLOAD_CAPACITY 1024U

static const SubGhzBlockConst subghz_protocol_subaru_v1_const = {
    .te_short = SUBARU_V1_TE_HALF,
    .te_long = SUBARU_V1_TE_PREAMBLE,
    .te_delta = 60,
    .min_count_bit_for_found = SUBARU_V1_DATA_BITS,
};

typedef enum {
    SubaruV1DecoderStepReset = 0,
    SubaruV1DecoderStepPreamble,
    SubaruV1DecoderStepData,
} SubaruV1DecoderStep;

typedef struct SubGhzProtocolDecoderSubaruV1 {
    SubGhzProtocolDecoderBase base;
    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    SubaruV1DecoderStep step;
    uint16_t preamble;
    uint16_t halves; // number of half-bits accumulated
    bool pending_first; // first half of the pair in progress (valid when halves is odd)
    uint64_t data; // decoded 56-bit frame (pairs 1..56)

    uint32_t serial;
    uint8_t btn;
    uint32_t cnt;
} SubGhzProtocolDecoderSubaruV1;

typedef struct SubGhzProtocolEncoderSubaruV1 {
    SubGhzProtocolEncoderBase base;
    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;

    uint64_t data;
    uint32_t serial;
    uint8_t btn;
    uint32_t cnt;
} SubGhzProtocolEncoderSubaruV1;

SUBGHZ_ASSERT_ENCODER_COMMON_LAYOUT(SubGhzProtocolEncoderSubaruV1);

// ============================================================================
// SHARED FRAME MATH
// ============================================================================

static const char* subaru_v1_get_button_name(uint8_t btn) {
    switch(btn & 0x0F) {
    case 0x1:
        return "Lock";
    case 0x2:
        return "Unlock";
    case 0xB:
        return "Trunk";
    case 0xA:
        return "Panic";
    default:
        return "Unknown";
    }
}

static void subaru_v1_bytes_of(uint64_t data, uint8_t b[7]) {
    for(size_t i = 0; i < 7; i++) {
        b[i] = (uint8_t)((data >> ((6U - i) * 8U)) & 0xFFU);
    }
}

static uint64_t subaru_v1_data_of(const uint8_t b[7]) {
    uint64_t data = 0;
    for(size_t i = 0; i < 7; i++) {
        data = (data << 8U) | b[i];
    }
    return data;
}

static uint8_t subaru_v1_check_byte(const uint8_t b[7]) {
    uint8_t acc = 0;
    for(size_t i = 0; i < 6; i++) {
        acc ^= b[i];
    }
    return (uint8_t)(acc + 1U);
}

static bool subaru_v1_crc_valid(uint64_t data) {
    uint8_t b[7];
    subaru_v1_bytes_of(data, b);
    return subaru_v1_check_byte(b) == b[6];
}

static void subaru_v1_decode_fields(
    uint64_t data,
    uint32_t* out_serial,
    uint8_t* out_btn,
    uint32_t* out_cnt) {
    uint8_t b[7];
    subaru_v1_bytes_of(data, b);
    *out_serial = ((uint32_t)b[0] << 16) | ((uint32_t)b[1] << 8) | b[2];
    *out_btn = (uint8_t)(b[3] >> 4);
    *out_cnt = (((uint32_t)(b[3] & 0x0F)) << 16) | ((uint32_t)b[4] << 8) | b[5];
}

static uint64_t subaru_v1_build_data(uint32_t serial, uint8_t btn, uint32_t cnt) {
    uint8_t b[7];
    cnt &= SUBARU_V1_COUNTER_MASK;
    b[0] = (uint8_t)(serial >> 16);
    b[1] = (uint8_t)(serial >> 8);
    b[2] = (uint8_t)(serial);
    b[3] = (uint8_t)(((btn & 0x0F) << 4) | ((cnt >> 16) & 0x0F));
    b[4] = (uint8_t)(cnt >> 8);
    b[5] = (uint8_t)(cnt);
    b[6] = subaru_v1_check_byte(b);
    return subaru_v1_data_of(b);
}

// ============================================================================
// CUSTOM BUTTON MAPPING (encoder)
// ============================================================================

static uint8_t subaru_v1_get_btn_code(void) {
    switch(subghz_custom_btn_get()) {
    case SUBGHZ_CUSTOM_BTN_UP:
        return 0x1; // Lock
    case SUBGHZ_CUSTOM_BTN_OK:
        return 0x2; // Unlock
    case SUBGHZ_CUSTOM_BTN_DOWN:
        return 0xB; // Trunk
    case SUBGHZ_CUSTOM_BTN_LEFT:
        return 0xA; // Panic
    default:
        return subghz_custom_btn_get_original();
    }
}

static inline void subaru_v1_encoder_apply_button(uint8_t* btn) {
    if(!subghz_custom_btn_has_original()) {
        subghz_custom_btn_set_original(*btn);
    }
    *btn = subaru_v1_get_btn_code();
    subghz_block_generic_global_button_override_get(btn);
}

static inline void subaru_v1_encoder_apply_counter(uint32_t* cnt) {
    if(!subghz_block_generic_global_counter_override_get(cnt)) {
        *cnt += furi_hal_subghz_get_rolling_counter_mult();
    }
    *cnt &= SUBARU_V1_COUNTER_MASK;
}

// ============================================================================
// REGISTRATION
// ============================================================================

static uint8_t subghz_protocol_decoder_subaru_v1_get_hash_data(void* context);

const SubGhzProtocolDecoder subghz_protocol_subaru_v1_decoder = {
    .alloc = subghz_protocol_decoder_subaru_v1_alloc,
    .free = subghz_protocol_decoder_common_free,
    .feed = subghz_protocol_decoder_subaru_v1_feed,
    .reset = subghz_protocol_decoder_subaru_v1_reset,
    .get_hash_data = subghz_protocol_decoder_subaru_v1_get_hash_data,
    .serialize = subghz_protocol_decoder_subaru_v1_serialize,
    .deserialize = subghz_protocol_decoder_subaru_v1_deserialize,
    .get_string = subghz_protocol_decoder_subaru_v1_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_subaru_v1_encoder = {
    .alloc = subghz_protocol_encoder_subaru_v1_alloc,
    .free = subghz_protocol_encoder_common_free,
    .deserialize = subghz_protocol_encoder_subaru_v1_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_subaru_v1 = {
    .name = SUBGHZ_PROTOCOL_SUBARU_V1_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_315 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,
    .decoder = &subghz_protocol_subaru_v1_decoder,
    .encoder = &subghz_protocol_subaru_v1_encoder,
};

// ============================================================================
// ENCODER
// ============================================================================

void* subghz_protocol_encoder_subaru_v1_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolEncoderSubaruV1* instance = malloc(sizeof(SubGhzProtocolEncoderSubaruV1));

    instance->base.protocol = &subghz_protocol_subaru_v1;
    instance->generic.protocol_name = instance->base.protocol->name;

    instance->encoder.repeat = 1;
    instance->encoder.size_upload = SUBARU_V1_UPLOAD_CAPACITY;
    instance->encoder.upload = malloc(instance->encoder.size_upload * sizeof(LevelDuration));
    instance->encoder.is_running = false;
    instance->encoder.front = 0;

    instance->data = 0;
    instance->serial = 0;
    instance->btn = 0;
    instance->cnt = 0;

    return instance;
}

/* Half-bit levels of one frame: start bit 0 ("01"), then 56 data bits MSB first. */
static void subaru_v1_frame_halves(uint64_t data, bool halves[SUBARU_V1_HALVES]) {
    halves[0] = false;
    halves[1] = true;
    for(uint32_t i = 0; i < SUBARU_V1_DATA_BITS; i++) {
        bool one = ((data >> (SUBARU_V1_DATA_BITS - 1U - i)) & 1U) != 0;
        halves[2U + 2U * i] = one; // "10" = 1, "01" = 0
        halves[2U + 2U * i + 1U] = !one;
    }
}

static size_t subaru_v1_emit_copy(
    LevelDuration* up,
    size_t index,
    size_t cap,
    uint16_t preamble_count,
    const bool halves[SUBARU_V1_HALVES]) {
    for(uint16_t p = 0; p < preamble_count; p++) {
        if(index < cap) up[index++] = level_duration_make((p % 2U) == 0U, SUBARU_V1_TE_PREAMBLE);
    }
    uint32_t i = 0;
    while(i < SUBARU_V1_HALVES) {
        uint32_t run = 1;
        while((i + run) < SUBARU_V1_HALVES && halves[i + run] == halves[i]) {
            run++;
        }
        uint32_t d = run * SUBARU_V1_TE_HALF;
        if((i + run) == SUBARU_V1_HALVES && !halves[i]) {
            d += SUBARU_V1_GAP_US; // the last LOW half runs into the gap
        }
        if(index < cap) up[index++] = level_duration_make(halves[i], d);
        i += run;
    }
    if(halves[SUBARU_V1_HALVES - 1U]) {
        if(index < cap) up[index++] = level_duration_make(false, SUBARU_V1_GAP_US);
    }
    return index;
}

static void subghz_protocol_encoder_subaru_v1_get_upload(SubGhzProtocolEncoderSubaruV1* instance) {
    furi_check(instance);

    bool halves[SUBARU_V1_HALVES];
    subaru_v1_frame_halves(instance->data, halves);

    LevelDuration* up = instance->encoder.upload;
    size_t index = 0;
    for(uint32_t copy = 0; copy < SUBARU_V1_COPIES; copy++) {
        uint16_t pre = (copy == 0) ? SUBARU_V1_PRE_FIRST : SUBARU_V1_PRE_REPEAT;
        index = subaru_v1_emit_copy(up, index, SUBARU_V1_UPLOAD_CAPACITY, pre, halves);
    }

    instance->encoder.size_upload = index;
    instance->encoder.front = 0;

    FURI_LOG_I(
        TAG,
        "Upload: serial=0x%06lX btn=0x%X cnt=0x%05lX, %zu elements",
        (unsigned long)instance->serial,
        instance->btn,
        (unsigned long)instance->cnt,
        instance->encoder.size_upload);
}

SUBGHZ_EXTERNAL_ENCODER(subaru_v1)(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolEncoderSubaruV1* instance = context;
    SubGhzProtocolStatus ret = SubGhzProtocolStatusError;

    instance->encoder.is_running = false;
    instance->encoder.front = 0;

    do {
        ret = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic,
            flipper_format,
            subghz_protocol_subaru_v1_const.min_count_bit_for_found);
        if(ret != SubGhzProtocolStatusOk) {
            break;
        }

        uint32_t serial = 0;
        uint8_t btn = 0;
        uint32_t cnt = 0;
        subaru_v1_decode_fields(instance->generic.data, &serial, &btn, &cnt);

        uint8_t btn_cur = btn;
        subaru_v1_encoder_apply_button(&btn_cur);
        subaru_v1_encoder_apply_counter(&cnt);

        instance->serial = serial & 0xFFFFFFUL;
        instance->btn = (uint8_t)(btn_cur & 0x0F);
        instance->cnt = cnt & SUBARU_V1_COUNTER_MASK;
        instance->data = subaru_v1_build_data(instance->serial, instance->btn, instance->cnt);

        instance->generic.data = instance->data;
        instance->generic.data_count_bit = SUBARU_V1_DATA_BITS;
        instance->generic.serial = instance->serial;
        instance->generic.btn = instance->btn;
        instance->generic.cnt = instance->cnt;
        subghz_block_generic_global.current_cnt = instance->cnt;

        flipper_format_rewind(flipper_format);
        if(!flipper_format_read_uint32(
               flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1)) {
            instance->encoder.repeat = 1;
        }

        subghz_protocol_encoder_subaru_v1_get_upload(instance);
        instance->encoder.is_running = true;
        ret = SubGhzProtocolStatusOk;
    } while(false);

    return ret;
}

// ============================================================================
// DECODER
// ============================================================================

void* subghz_protocol_decoder_subaru_v1_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderSubaruV1* instance = malloc(sizeof(SubGhzProtocolDecoderSubaruV1));
    instance->base.protocol = &subghz_protocol_subaru_v1;
    instance->generic.protocol_name = instance->base.protocol->name;
    instance->step = SubaruV1DecoderStepReset;
    instance->preamble = 0;
    instance->halves = 0;
    instance->pending_first = false;
    instance->data = 0;
    return instance;
}

void subghz_protocol_decoder_subaru_v1_reset(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderSubaruV1* instance = context;
    instance->step = SubaruV1DecoderStepReset;
    instance->preamble = 0;
    instance->halves = 0;
    instance->pending_first = false;
    instance->data = 0;
}

/* Append one half-bit level. Returns false on an invalid Manchester pair (and the
 * first pair, the start bit, must be "01"). Accumulates the 56 data bits (pairs 1..56). */
static bool subaru_v1_push_half(SubGhzProtocolDecoderSubaruV1* instance, bool level) {
    if(instance->halves >= SUBARU_V1_HALVES) {
        return false;
    }
    if((instance->halves & 1U) == 0U) {
        // first half of a pair
        instance->pending_first = level;
        instance->halves++;
        return true;
    }
    // second half completes the pair
    bool first = instance->pending_first;
    instance->halves++;
    bool valid = (first != level) && ((instance->halves != 2U) || level);
    if(valid) {
        uint16_t pair_index = (uint16_t)((instance->halves / 2U) - 1U); // 0 = start bit
        if(pair_index >= 1U) {
            instance->data = (instance->data << 1U) | (first ? 1U : 0U); // "10" = 1
        }
    }
    return valid;
}

static void subaru_v1_report(SubGhzProtocolDecoderSubaruV1* instance) {
    if(instance->halves != SUBARU_V1_HALVES) {
        return;
    }
    if(!subaru_v1_crc_valid(instance->data)) {
        return;
    }

    instance->generic.data = instance->data;
    instance->generic.data_count_bit = SUBARU_V1_DATA_BITS;
    subaru_v1_decode_fields(instance->data, &instance->serial, &instance->btn, &instance->cnt);
    instance->generic.serial = instance->serial;
    instance->generic.btn = instance->btn;
    instance->generic.cnt = instance->cnt;

    instance->decoder.decode_data = instance->data;
    instance->decoder.decode_count_bit = SUBARU_V1_DATA_BITS;

    if(instance->base.callback) {
        instance->base.callback(&instance->base, instance->base.context);
    }
}

void subghz_protocol_decoder_subaru_v1_feed(void* context, bool level, uint32_t duration) {
    furi_check(context);
    SubGhzProtocolDecoderSubaruV1* instance = context;

    bool is_pre = (duration >= SUBARU_V1_PRE_MIN) && (duration < SUBARU_V1_PRE_MAX);
    bool is_half = (duration >= SUBARU_V1_HALF_MIN) && (duration < SUBARU_V1_HALF_MAX);

    switch(instance->step) {
    case SubaruV1DecoderStepReset:
        if(is_pre) {
            instance->preamble = 1;
            instance->step = SubaruV1DecoderStepPreamble;
        }
        break;

    case SubaruV1DecoderStepPreamble:
        if(is_pre) {
            if(instance->preamble < 0xFFFF) instance->preamble++;
        } else if(instance->preamble >= SUBARU_V1_PREAMBLE_MIN && !level && is_half) {
            // start bit's LOW half: the frame begins
            instance->halves = 0;
            instance->pending_first = false;
            instance->data = 0;
            instance->step = SubaruV1DecoderStepData;
            subaru_v1_push_half(instance, false);
        } else {
            subghz_protocol_decoder_subaru_v1_reset(instance);
        }
        break;

    case SubaruV1DecoderStepData:
        if(duration >= SUBARU_V1_PRE_MAX) {
            // the gap: its first half is the last bit's second (LOW) half
            if(subaru_v1_push_half(instance, level)) {
                subaru_v1_report(instance);
            }
            subghz_protocol_decoder_subaru_v1_reset(instance);
            return;
        } else if(is_half) {
            if(!subaru_v1_push_half(instance, level)) {
                subghz_protocol_decoder_subaru_v1_reset(instance);
                return;
            }
        } else if(is_pre) {
            if(!(subaru_v1_push_half(instance, level) && subaru_v1_push_half(instance, level))) {
                subghz_protocol_decoder_subaru_v1_reset(instance);
                return;
            }
        } else {
            subghz_protocol_decoder_subaru_v1_reset(instance);
            return;
        }

        if(instance->halves == SUBARU_V1_HALVES) {
            subaru_v1_report(instance);
            subghz_protocol_decoder_subaru_v1_reset(instance);
        }
        break;
    }
}

static uint8_t subghz_protocol_decoder_subaru_v1_get_hash_data(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderSubaruV1* instance = context;
    uint8_t b[7];
    subaru_v1_bytes_of(instance->generic.data, b);
    uint8_t hash = 0;
    for(size_t i = 0; i < 7; i++) {
        hash ^= b[i];
    }
    return hash;
}

SubGhzProtocolStatus subghz_protocol_decoder_subaru_v1_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_check(context);
    SubGhzProtocolDecoderSubaruV1* instance = context;

    subaru_v1_decode_fields(
        instance->generic.data, &instance->serial, &instance->btn, &instance->cnt);
    instance->generic.serial = instance->serial;
    instance->generic.btn = instance->btn;
    instance->generic.cnt = instance->cnt;

    SubGhzProtocolStatus ret =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }

    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Serial", &instance->serial, 1);
    {
        uint32_t btn_u32 = instance->btn;
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_uint32(flipper_format, "Btn", &btn_u32, 1);
    }
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &instance->cnt, 1);

    FuriString* display = furi_string_alloc();
    furi_string_printf(
        display,
        "%s - %s",
        instance->generic.protocol_name,
        subaru_v1_get_button_name(instance->btn));
    flipper_format_rewind(flipper_format);
    flipper_format_write_string_cstr(flipper_format, "Disp", furi_string_get_cstr(display));
    furi_string_free(display);

    return ret;
}

SubGhzProtocolStatus
    subghz_protocol_decoder_subaru_v1_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolDecoderSubaruV1* instance = context;
    SubGhzProtocolStatus ret = subghz_block_generic_deserialize_check_count_bit(
        &instance->generic,
        flipper_format,
        subghz_protocol_subaru_v1_const.min_count_bit_for_found);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }
    if(!subaru_v1_crc_valid(instance->generic.data)) {
        return SubGhzProtocolStatusErrorValueBitCount;
    }
    return SubGhzProtocolStatusOk;
}

void subghz_protocol_decoder_subaru_v1_get_string(void* context, FuriString* output) {
    furi_check(context);
    SubGhzProtocolDecoderSubaruV1* instance = context;

    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.cnt_is_available = true;
    subghz_block_generic_global.btn_length_bit = 4;
    subghz_block_generic_global.cnt_length_bit = 20;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.current_cnt = instance->generic.cnt;
    if(!subghz_custom_btn_has_original()) {
        subghz_custom_btn_set_original(instance->generic.btn);
    }
    subghz_custom_btn_set_max(4);

    subaru_v1_decode_fields(
        instance->generic.data, &instance->serial, &instance->btn, &instance->cnt);
    instance->generic.serial = instance->serial;
    instance->generic.btn = instance->btn;
    instance->generic.cnt = instance->cnt;

    furi_string_cat_printf(
        output,
        "%s %dbit\r\n"
        "Key:%014llX\r\n"
        "Sn:%06lX Btn:%02X [%s]\r\nCnt:%05lX\r\n",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        (unsigned long long)instance->generic.data,
        (unsigned long)instance->serial,
        instance->btn,
        subaru_v1_get_button_name(instance->btn),
        (unsigned long)instance->cnt);
}
