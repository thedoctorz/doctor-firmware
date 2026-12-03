#include "../encoder_plugin.h"
#include "vw_1.h"
#include "common.h"

#include "../blocks/const.h"
#include "../blocks/custom_btn_i.h"
#include "../blocks/decoder.h"
#include "../blocks/encoder.h"
#include "../blocks/generic.h"
#include "../blocks/math.h"

#include <stdlib.h>
#include <string.h>

#define TAG "Vw1"

/* Garcia et al. VW-1 (USENIX Security 2016 §3.2): no secret key — UID + 24-bit LFSR
 * from one capture is enough for the next press. Port of KAT src/protocols/vw_1.rs. */

#define VW_1_UNIT           500U
#define VW_1_FRAME_BITS     60U
#define VW_1_POLY           0x1000087UL
#define VW_1_STEP_TICKS     23U
#define VW_1_UNLOCK         1U
#define VW_1_LOCK           2U
#define VW_1_COPIES         3U
#define VW_1_COPY_GAP_US    10000U
#define VW_1_GAP_MIN_US     2500U
#define VW_1_END_GAP_US     100000U
#define VW_1_UPLOAD_CAPACITY 400U

static const SubGhzBlockConst subghz_protocol_vw_1_const = {
    .te_short = VW_1_UNIT,
    .te_long = 2 * VW_1_UNIT,
    .te_delta = VW_1_UNIT / 2,
    .min_count_bit_for_found = VW_1_FRAME_BITS,
};

typedef enum {
    Vw1DecoderStepIdle = 0,
    Vw1DecoderStepStartLow,
    Vw1DecoderStepBitHigh,
    Vw1DecoderStepBitLow,
    Vw1DecoderStepStop,
    Vw1DecoderStepGap,
} Vw1DecoderStep;

struct SubGhzProtocolDecoderVw1 {
    SubGhzProtocolDecoderBase base;
    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;

    uint64_t frame;
    uint8_t bit_count;
    bool high_long;
};

struct SubGhzProtocolEncoderVw1 {
    SubGhzProtocolEncoderBase base;
    SubGhzProtocolBlockEncoder encoder;
    SubGhzBlockGeneric generic;
};

SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(struct SubGhzProtocolDecoderVw1);
SUBGHZ_ASSERT_ENCODER_GENERIC_LAYOUT(struct SubGhzProtocolEncoderVw1);

static bool vw_1_is_short(uint32_t d) {
    return d >= 250U && d <= 750U;
}

static bool vw_1_is_long(uint32_t d) {
    return d >= 751U && d <= 1250U;
}

static bool vw_1_is_start(uint32_t d) {
    return d >= 1251U && d <= 2200U;
}

static uint32_t vw_1_tick(uint32_t state) {
    state <<= 1;
    if(state & 0x1000000UL) {
        state ^= VW_1_POLY;
    }
    return state & 0xFFFFFFUL;
}

static uint32_t vw_1_step(uint32_t state) {
    for(uint32_t i = 0; i < VW_1_STEP_TICKS; i++) {
        state = vw_1_tick(state);
    }
    return state;
}

static bool vw_1_parse(uint64_t frame, uint32_t* uid, uint32_t* state, uint8_t* button) {
    const uint8_t s0 = (uint8_t)((frame >> 32) & 0xFFU);
    const uint8_t s1 = (uint8_t)((frame >> 40) & 0xFFU);
    const uint8_t s2 = (uint8_t)((frame >> 48) & 0xFFU);
    const uint32_t st = (uint32_t)s0 | ((uint32_t)s1 << 8) | ((uint32_t)s2 << 16);
    const uint8_t btn = (uint8_t)((frame >> 56) & 0xFU);
    if(st == 0U || (btn != VW_1_UNLOCK && btn != VW_1_LOCK)) {
        return false;
    }
    const uint8_t m = (uint8_t)(s0 ^ s1 ^ s2);
    const uint32_t id = ((uint32_t)(((frame >> 0) & 0xFFU) ^ m) << 24) |
                        ((uint32_t)(((frame >> 8) & 0xFFU) ^ m) << 16) |
                        ((uint32_t)(((frame >> 16) & 0xFFU) ^ m) << 8) |
                        ((uint32_t)(((frame >> 24) & 0xFFU) ^ m));
    if(uid) *uid = id;
    if(state) *state = st;
    if(button) *button = btn;
    return true;
}

static uint64_t vw_1_build_frame(uint32_t uid, uint32_t state, uint8_t button) {
    const uint8_t s0 = (uint8_t)(state);
    const uint8_t s1 = (uint8_t)(state >> 8);
    const uint8_t s2 = (uint8_t)(state >> 16);
    const uint8_t m = (uint8_t)(s0 ^ s1 ^ s2);
    const uint8_t by[7] = {
        (uint8_t)(((uid >> 24) & 0xFFU) ^ m),
        (uint8_t)(((uid >> 16) & 0xFFU) ^ m),
        (uint8_t)(((uid >> 8) & 0xFFU) ^ m),
        (uint8_t)((uid & 0xFFU) ^ m),
        s0,
        s1,
        s2,
    };
    uint64_t frame = 0;
    for(size_t k = 0; k < 7; k++) {
        frame |= ((uint64_t)by[k]) << (8U * k);
    }
    return frame | (((uint64_t)(button & 0xFU)) << 56);
}

static const char* vw_1_button_name(uint8_t button) {
    switch(button) {
    case VW_1_UNLOCK:
        return "Unlock";
    case VW_1_LOCK:
        return "Lock";
    default:
        return "Unknown";
    }
}

static void vw_1_fill_generic(SubGhzBlockGeneric* generic, uint64_t frame) {
    uint32_t uid = 0;
    uint32_t state = 0;
    uint8_t btn = 0;
    if(!vw_1_parse(frame, &uid, &state, &btn)) {
        return;
    }
    generic->data = frame;
    generic->data_count_bit = VW_1_FRAME_BITS;
    generic->serial = uid;
    generic->btn = btn;
    generic->extra = state;
    generic->cnt = state;
}

static uint8_t vw_1_get_btn_code(uint8_t original) {
    switch(subghz_custom_btn_get()) {
    case SUBGHZ_CUSTOM_BTN_UP:
        return VW_1_LOCK;
    case SUBGHZ_CUSTOM_BTN_OK:
        return VW_1_UNLOCK;
    default:
        return original;
    }
}

static void vw_1_encoder_apply_button(uint8_t* btn) {
    if(!subghz_custom_btn_has_original()) {
        subghz_custom_btn_set_original(*btn);
    }
    *btn = vw_1_get_btn_code(*btn);
    subghz_block_generic_global_button_override_get(btn);
    if(*btn != VW_1_UNLOCK && *btn != VW_1_LOCK) {
        *btn = subghz_custom_btn_get_original();
    }
}

static void vw_1_encoder_apply_state(uint32_t* state) {
    uint32_t steps = 1;
    if(subghz_block_generic_global_counter_override_get(state)) {
        *state &= 0xFFFFFFUL;
        if(*state == 0U) *state = 1U;
        return;
    }
    const int32_t mult = furi_hal_subghz_get_rolling_counter_mult();
    if(mult > 0) {
        steps = (uint32_t)mult;
    }
    for(uint32_t i = 0; i < steps; i++) {
        *state = vw_1_step(*state);
    }
}

static size_t vw_1_emit(
    LevelDuration* up,
    size_t index,
    size_t cap,
    bool level,
    uint32_t us) {
    if(index < cap) {
        up[index++] = level_duration_make(level, us);
    }
    return index;
}

static void subghz_protocol_encoder_vw_1_get_upload(SubGhzProtocolEncoderVw1* instance) {
    LevelDuration* up = instance->encoder.upload;
    size_t index = 0;
    const uint64_t frame = instance->generic.data;

    for(uint32_t copy = 0; copy < VW_1_COPIES; copy++) {
        index = vw_1_emit(up, index, VW_1_UPLOAD_CAPACITY, true, 3U * VW_1_UNIT);
        index = vw_1_emit(up, index, VW_1_UPLOAD_CAPACITY, false, 3U * VW_1_UNIT);
        for(uint32_t i = 0; i < VW_1_FRAME_BITS; i++) {
            const bool one = ((frame >> i) & 1U) != 0;
            index = vw_1_emit(
                up, index, VW_1_UPLOAD_CAPACITY, true, one ? (2U * VW_1_UNIT) : VW_1_UNIT);
            index = vw_1_emit(
                up, index, VW_1_UPLOAD_CAPACITY, false, one ? VW_1_UNIT : (2U * VW_1_UNIT));
        }
        index = vw_1_emit(up, index, VW_1_UPLOAD_CAPACITY, true, 2U * VW_1_UNIT);
        index = vw_1_emit(
            up,
            index,
            VW_1_UPLOAD_CAPACITY,
            false,
            (copy + 1U < VW_1_COPIES) ? VW_1_COPY_GAP_US : VW_1_END_GAP_US);
    }

    instance->encoder.size_upload = index;
    instance->encoder.front = 0;
}

static uint8_t subghz_protocol_decoder_vw_1_get_hash_data(void* context) {
    SubGhzProtocolDecoderVw1* instance = context;
    return subghz_protocol_blocks_get_hash_data(
        &instance->decoder, (instance->decoder.decode_count_bit / 8U) + 1U);
}

const SubGhzProtocolDecoder subghz_protocol_vw_1_decoder = {
    .alloc = subghz_protocol_decoder_vw_1_alloc,
    .free = subghz_protocol_decoder_common_free,
    .feed = subghz_protocol_decoder_vw_1_feed,
    .reset = subghz_protocol_decoder_vw_1_reset,
    .get_hash_data = subghz_protocol_decoder_vw_1_get_hash_data,
    .serialize = subghz_protocol_decoder_vw_1_serialize,
    .deserialize = subghz_protocol_decoder_vw_1_deserialize,
    .get_string = subghz_protocol_decoder_vw_1_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_vw_1_encoder = {
    .alloc = subghz_protocol_encoder_vw_1_alloc,
    .free = subghz_protocol_encoder_common_free,
    .deserialize = subghz_protocol_encoder_vw_1_deserialize,
    .stop = subghz_protocol_encoder_common_stop,
    .yield = subghz_protocol_encoder_common_yield,
};

const SubGhzProtocol subghz_protocol_vw_1 = {
    .name = SUBGHZ_PROTOCOL_VW_1_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_AM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,
    .decoder = &subghz_protocol_vw_1_decoder,
    .encoder = &subghz_protocol_vw_1_encoder,
};

void* subghz_protocol_encoder_vw_1_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolEncoderVw1* instance = malloc(sizeof(SubGhzProtocolEncoderVw1));
    instance->base.protocol = &subghz_protocol_vw_1;
    instance->generic.protocol_name = instance->base.protocol->name;
    instance->encoder.repeat = 1;
    instance->encoder.size_upload = VW_1_UPLOAD_CAPACITY;
    instance->encoder.upload = malloc(VW_1_UPLOAD_CAPACITY * sizeof(LevelDuration));
    instance->encoder.is_running = false;
    instance->encoder.front = 0;
    return instance;
}

SUBGHZ_EXTERNAL_ENCODER(vw_1)(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolEncoderVw1* instance = context;
    SubGhzProtocolStatus ret = SubGhzProtocolStatusError;

    instance->encoder.is_running = false;
    instance->encoder.front = 0;

    do {
        ret = subghz_block_generic_deserialize_check_count_bit(
            &instance->generic,
            flipper_format,
            subghz_protocol_vw_1_const.min_count_bit_for_found);
        if(ret != SubGhzProtocolStatusOk) {
            break;
        }

        uint32_t uid = 0;
        uint32_t state = 0;
        uint8_t btn = 0;
        if(!vw_1_parse(instance->generic.data, &uid, &state, &btn)) {
            ret = SubGhzProtocolStatusErrorValueBitCount;
            break;
        }

        /* Optional State line overrides the register recovered from Key. */
        uint32_t state_u32 = 0;
        flipper_format_rewind(flipper_format);
        if(flipper_format_read_uint32(flipper_format, "State", &state_u32, 1)) {
            state = state_u32 & 0xFFFFFFUL;
            if(state == 0U) {
                ret = SubGhzProtocolStatusErrorValueBitCount;
                break;
            }
        }

        vw_1_encoder_apply_button(&btn);
        vw_1_encoder_apply_state(&state);

        instance->generic.data = vw_1_build_frame(uid, state, btn);
        instance->generic.data_count_bit = VW_1_FRAME_BITS;
        instance->generic.serial = uid;
        instance->generic.btn = btn;
        instance->generic.extra = state;
        instance->generic.cnt = state;
        subghz_block_generic_global.current_cnt = state;

        flipper_format_rewind(flipper_format);
        if(!flipper_format_read_uint32(
               flipper_format, "Repeat", (uint32_t*)&instance->encoder.repeat, 1)) {
            instance->encoder.repeat = 1;
        }

        subghz_protocol_encoder_vw_1_get_upload(instance);

        uint8_t key_data[sizeof(uint64_t)] = {0};
        for(size_t i = 0; i < sizeof(uint64_t); i++) {
            key_data[sizeof(uint64_t) - i - 1] = (instance->generic.data >> (i * 8)) & 0xFF;
        }
        flipper_format_rewind(flipper_format);
        if(!flipper_format_update_hex(flipper_format, "Key", key_data, sizeof(uint64_t))) {
            FURI_LOG_E(TAG, "Unable to update Key");
            break;
        }
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_uint32(flipper_format, "State", &state, 1);
        {
            uint32_t btn_u32 = btn;
            flipper_format_rewind(flipper_format);
            flipper_format_insert_or_update_uint32(flipper_format, "Btn", &btn_u32, 1);
        }
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_uint32(flipper_format, "Serial", &uid, 1);

        instance->encoder.is_running = true;
        ret = SubGhzProtocolStatusOk;
    } while(false);

    return ret;
}

void* subghz_protocol_decoder_vw_1_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderVw1* instance =
        subghz_protocol_decoder_common_alloc(sizeof(SubGhzProtocolDecoderVw1), &subghz_protocol_vw_1);
    instance->frame = 0;
    instance->bit_count = 0;
    instance->high_long = false;
    return instance;
}

void subghz_protocol_decoder_vw_1_reset(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderVw1* instance = context;
    instance->decoder.parser_step = Vw1DecoderStepIdle;
    instance->frame = 0;
    instance->bit_count = 0;
    instance->high_long = false;
}

static void vw_1_restart(SubGhzProtocolDecoderVw1* instance, bool level, uint32_t duration) {
    if(level && vw_1_is_start(duration)) {
        instance->decoder.parser_step = Vw1DecoderStepStartLow;
    } else {
        instance->decoder.parser_step = Vw1DecoderStepIdle;
    }
    instance->frame = 0;
    instance->bit_count = 0;
}

static void vw_1_commit(SubGhzProtocolDecoderVw1* instance) {
    uint32_t uid = 0;
    uint32_t state = 0;
    uint8_t btn = 0;
    if(!vw_1_parse(instance->frame, &uid, &state, &btn)) {
        return;
    }

    instance->generic.data = instance->frame;
    instance->generic.data_count_bit = VW_1_FRAME_BITS;
    instance->generic.serial = uid;
    instance->generic.btn = btn;
    instance->generic.extra = state;
    instance->generic.cnt = state;
    instance->decoder.decode_data = instance->frame;
    instance->decoder.decode_count_bit = VW_1_FRAME_BITS;

    if(instance->base.callback) {
        instance->base.callback(&instance->base, instance->base.context);
    }
}

void subghz_protocol_decoder_vw_1_feed(void* context, bool level, uint32_t duration) {
    furi_check(context);
    SubGhzProtocolDecoderVw1* instance = context;

    switch(instance->decoder.parser_step) {
    case Vw1DecoderStepIdle:
        if(level && vw_1_is_start(duration)) {
            instance->decoder.parser_step = Vw1DecoderStepStartLow;
        }
        break;

    case Vw1DecoderStepStartLow:
        if(!level && vw_1_is_start(duration)) {
            instance->frame = 0;
            instance->bit_count = 0;
            instance->decoder.parser_step = Vw1DecoderStepBitHigh;
        } else {
            vw_1_restart(instance, level, duration);
        }
        break;

    case Vw1DecoderStepBitHigh:
        if(level && vw_1_is_short(duration)) {
            instance->high_long = false;
            instance->decoder.parser_step = Vw1DecoderStepBitLow;
        } else if(level && vw_1_is_long(duration)) {
            instance->high_long = true;
            instance->decoder.parser_step = Vw1DecoderStepBitLow;
        } else {
            vw_1_restart(instance, level, duration);
        }
        break;

    case Vw1DecoderStepBitLow: {
        bool bit_ok = false;
        bool bit = false;
        if(!level && !instance->high_long && vw_1_is_long(duration)) {
            bit = false;
            bit_ok = true;
        } else if(!level && instance->high_long && vw_1_is_short(duration)) {
            bit = true;
            bit_ok = true;
        }
        if(!bit_ok) {
            vw_1_restart(instance, level, duration);
            break;
        }
        instance->frame |= ((uint64_t)(bit ? 1U : 0U)) << instance->bit_count;
        instance->bit_count++;
        if(instance->bit_count == VW_1_FRAME_BITS) {
            instance->decoder.parser_step = Vw1DecoderStepStop;
        } else {
            instance->decoder.parser_step = Vw1DecoderStepBitHigh;
        }
        break;
    }

    case Vw1DecoderStepStop:
        if(level && (vw_1_is_long(duration) || vw_1_is_start(duration))) {
            instance->decoder.parser_step = Vw1DecoderStepGap;
        } else {
            vw_1_restart(instance, level, duration);
        }
        break;

    case Vw1DecoderStepGap:
        if(!level && duration >= VW_1_GAP_MIN_US) {
            vw_1_commit(instance);
            instance->decoder.parser_step = Vw1DecoderStepIdle;
            instance->frame = 0;
            instance->bit_count = 0;
        } else {
            vw_1_restart(instance, level, duration);
        }
        break;

    default:
        instance->decoder.parser_step = Vw1DecoderStepIdle;
        break;
    }
}

SubGhzProtocolStatus subghz_protocol_decoder_vw_1_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset) {
    furi_check(context);
    SubGhzProtocolDecoderVw1* instance = context;

    vw_1_fill_generic(&instance->generic, instance->generic.data);

    SubGhzProtocolStatus ret =
        subghz_block_generic_serialize(&instance->generic, flipper_format, preset);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }

    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Serial", &instance->generic.serial, 1);
    {
        uint32_t btn_u32 = instance->generic.btn;
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_uint32(flipper_format, "Btn", &btn_u32, 1);
    }
    {
        uint32_t state = (uint32_t)instance->generic.extra;
        flipper_format_rewind(flipper_format);
        flipper_format_insert_or_update_uint32(flipper_format, "State", &state, 1);
    }

    FuriString* display = furi_string_alloc();
    furi_string_printf(
        display,
        "%s - %s",
        instance->generic.protocol_name,
        vw_1_button_name(instance->generic.btn));
    flipper_format_rewind(flipper_format);
    flipper_format_write_string_cstr(flipper_format, "Disp", furi_string_get_cstr(display));
    furi_string_free(display);

    return ret;
}

SubGhzProtocolStatus
    subghz_protocol_decoder_vw_1_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolDecoderVw1* instance = context;
    SubGhzProtocolStatus ret = subghz_block_generic_deserialize_check_count_bit(
        &instance->generic,
        flipper_format,
        subghz_protocol_vw_1_const.min_count_bit_for_found);
    if(ret != SubGhzProtocolStatusOk) {
        return ret;
    }
    if(!vw_1_parse(instance->generic.data, NULL, NULL, NULL)) {
        return SubGhzProtocolStatusErrorValueBitCount;
    }
    vw_1_fill_generic(&instance->generic, instance->generic.data);
    return SubGhzProtocolStatusOk;
}

void subghz_protocol_decoder_vw_1_get_string(void* context, FuriString* output) {
    furi_check(context);
    SubGhzProtocolDecoderVw1* instance = context;

    vw_1_fill_generic(&instance->generic, instance->generic.data);

    subghz_block_generic_global.btn_is_available = true;
    subghz_block_generic_global.cnt_is_available = true;
    subghz_block_generic_global.btn_length_bit = 4;
    subghz_block_generic_global.cnt_length_bit = 24;
    subghz_block_generic_global.current_btn = instance->generic.btn;
    subghz_block_generic_global.current_cnt = instance->generic.cnt;
    if(!subghz_custom_btn_has_original()) {
        subghz_custom_btn_set_original(instance->generic.btn);
    }
    subghz_custom_btn_set_max(2);

    furi_string_cat_printf(
        output,
        "%s %dbit\r\n"
        "Key:%015llX\r\n"
        "Sn:%08lX Btn:%X [%s]\r\n"
        "State:%06lX\r\n",
        instance->generic.protocol_name,
        instance->generic.data_count_bit,
        (unsigned long long)instance->generic.data,
        (unsigned long)instance->generic.serial,
        instance->generic.btn,
        vw_1_button_name(instance->generic.btn),
        (unsigned long)instance->generic.extra);
}
