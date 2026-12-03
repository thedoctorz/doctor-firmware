#include "honda_rollback.h"
#include "common.h"
#include <lib/subghz/captured_press.h>

#include <stdlib.h>
#include <string.h>

#define HONDA_ROLLBACK_BITS         136U
#define HONDA_ROLLBACK_BYTES        17U
#define HONDA_ROLLBACK_SYMBOLS      512U
#define HONDA_ROLLBACK_PREAMBLE_MIN 48U
#define HONDA_ROLLBACK_SHORT        63U
#define HONDA_ROLLBACK_LONG         126U
#define HONDA_ROLLBACK_DELTA        25U
#define HONDA_ROLLBACK_REPLAY_MAX   (HONDA_ROLLBACK_SYMBOLS + 2U)

typedef struct {
    uint32_t te_q8, chips, prefix, suffix, flags;
} HondaRollbackTiming;

typedef struct {
    SubGhzProtocolDecoderBase base;
    SubGhzBlockDecoder decoder;
    SubGhzBlockGeneric generic;
    uint8_t symbols[HONDA_ROLLBACK_SYMBOLS / 8U];
    uint16_t symbol_count;
    bool overflow;
    bool have_level, last_level;
    uint8_t frame[HONDA_ROLLBACK_BYTES];
    bool have_frame;
    HondaRollbackTiming timing[4];
    uint32_t gaps[3];
    uint16_t frame_start, preamble_start;
    bool press;
    bool capture_disabled;
    bool in_callback;
    uint16_t raw[HONDA_ROLLBACK_REPLAY_MAX];
    uint16_t raw_count, leading, short_run;
    bool raw_overflow, raw_sync;
    uint32_t clock, raw_start, last_end;
    uint32_t train_start, train_elapsed, boundary_duration;
    bool train_first_level;

    uint8_t capture_phase;
    uint8_t first_frame[17];
} SubGhzProtocolDecoderHondaRollback;

SUBGHZ_ASSERT_DECODER_COMMON_LAYOUT(SubGhzProtocolDecoderHondaRollback);

static const SubGhzProtocol honda_rollback_partial;

static uint8_t honda_rollback_check(const uint8_t* frame) {
    uint8_t crc = 0;
    for(size_t byte = 0; byte < 16U; byte++) {
        for(uint8_t bit = 0; bit < 8U; bit++) {
            const bool feedback = ((crc >> 7U) ^ (frame[byte] >> (7U - bit))) & 1U;
            crc = ((crc << 1U) ^ (feedback ? 0x2FU : 0U)) & 0xFFU;
        }
    }
    return crc ^ 0x06U;
}

static bool honda_rollback_valid(const uint8_t* frame) {
    return frame[0] == 0x6CU && frame[16] == honda_rollback_check(frame);
}

static uint64_t honda_rollback_u64(const uint8_t* bytes) {
    uint64_t value = 0;
    for(size_t i = 0; i < 8U; i++)
        value = (value << 8U) | bytes[i];
    return value;
}

static void
    honda_rollback_set_frame(SubGhzProtocolDecoderHondaRollback* instance, const uint8_t* frame) {
    memcpy(instance->frame, frame, HONDA_ROLLBACK_BYTES);
    instance->have_frame = true;
    instance->press = false;
    instance->base.protocol = &honda_rollback_partial;
    instance->generic.data_count_bit = HONDA_ROLLBACK_BITS;
    instance->generic.data = honda_rollback_u64(frame);
    instance->generic.data_2 = honda_rollback_u64(frame + 8U);
    instance->generic.data_3 = frame[16];
    instance->generic.btn = (frame[8] == 0x21U || frame[8] == 0x22U) ? frame[8] : 0xFFU;
    instance->generic.serial = 0;
    instance->generic.cnt = 0;
}

static uint8_t
    honda_rollback_symbol(const SubGhzProtocolDecoderHondaRollback* instance, uint16_t index) {
    return (instance->symbols[index / 8U] >> (7U - (index % 8U))) & 1U;
}

static void honda_rollback_add_symbol(SubGhzProtocolDecoderHondaRollback* instance, bool level) {
    if(instance->symbol_count >= HONDA_ROLLBACK_SYMBOLS) {
        instance->overflow = true;
        return;
    }
    const uint16_t index = instance->symbol_count++;
    const uint8_t mask = 1U << (7U - (index % 8U));
    if(level) {
        instance->symbols[index / 8U] |= mask;
    } else {
        instance->symbols[index / 8U] &= ~mask;
    }
}

static bool honda_rollback_pair(const uint8_t* first, const uint8_t* second) {
    if((first[3] & 2U) || !(second[3] & 2U)) return false;
    for(unsigned i = 0; i < 16U; i++) {
        const uint8_t mask = i == 3U ? 0xFDU : 0xFFU;
        if((first[i] & mask) != (second[i] & mask)) return false;
    }
    return true;
}

static bool honda_rollback_timing_valid(const HondaRollbackTiming* t, bool data) {
    return t->te_q8 >= 38U * 256U && t->te_q8 <= 88U * 256U &&
           t->chips >= (data ? HONDA_ROLLBACK_PREAMBLE_MIN : 250U) &&
           t->chips <= (data ? HONDA_ROLLBACK_SYMBOLS - 2U * HONDA_ROLLBACK_BITS : 512U) &&
           t->prefix <= 2000U && t->suffix >= 2U && t->suffix <= 2000U &&
           t->flags <= (data ? 3U : 1U);
}

static bool
    honda_rollback_capture_add(SubGhzProtocolDecoderHondaRollback* instance, bool training) {
    HondaRollbackTiming timing = {0};
    uint32_t start, end_time = instance->clock;
    if(training) {
        if(!instance->short_run) return false;
        start = instance->train_start;
        timing.te_q8 =
            (instance->train_elapsed * 256U + instance->short_run / 2U) / instance->short_run;
        timing.chips = instance->short_run;
        timing.flags = instance->train_first_level ? 1U : 0U;
        timing.prefix = instance->raw_sync ? instance->raw[0] & 0x7FFFU : 0U;
        start -= timing.prefix;
        const uint32_t tail = instance->boundary_duration;
        timing.suffix = tail >= 150U && tail <= 500U ? tail : (timing.te_q8 + 128U) / 256U;
        end_time = instance->clock - tail + timing.suffix;
    } else {
        if(instance->raw_overflow || instance->raw_count < 2U) return false;
        start = instance->raw_start;
        uint32_t elapsed = 0, chips = 0;
        const unsigned first = instance->raw_sync ? 1U : 0U;
        const unsigned end = instance->raw_count - 1U;
        for(unsigned i = first; i < end; i++) {
            const uint32_t us = instance->raw[i] & 0x7FFFU;
            const unsigned n = us >= 38U && us <= 88U ? 1U : us >= 101U && us <= 151U ? 2U : 0U;
            if(!n) return false;
            elapsed += us;
            chips += n;
        }
        if(!chips) return false;
        timing.te_q8 = (elapsed * 256U + chips / 2U) / chips;
        timing.chips = (uint32_t)(instance->frame_start - instance->preamble_start);
        timing.prefix = instance->raw_sync ? instance->raw[0] & 0x7FFFU : 0U;
        timing.suffix = instance->raw[end] & 0x7FFFU;
        timing.flags = honda_rollback_symbol(instance, instance->preamble_start);
        if(instance->preamble_start) {
            const uint32_t skipped = (instance->preamble_start * timing.te_q8 + 128U) / 256U;
            if(timing.prefix)
                timing.prefix += skipped;
            else
                start += skipped;
        }
        const bool inverted = honda_rollback_symbol(instance, instance->frame_start);
        timing.flags |= inverted ? 2U : 0U;
        if(instance->symbol_count - instance->frame_start == 2U * HONDA_ROLLBACK_BITS)
            timing.suffix -= (timing.te_q8 + 128U) / 256U;
    }
    const unsigned phase = training ? (instance->capture_phase == 2U ? 2U : 0U) :
                                      instance->capture_phase;
    if(phase > 3U || !honda_rollback_timing_valid(&timing, !training)) return false;
    if(phase) {
        const uint32_t gap = start - instance->last_end;
        if(gap < 2U || gap > 1000000U) return false;
        instance->gaps[phase - 1U] = gap;
    }
    instance->timing[phase] = timing;
    instance->last_end = end_time;
    return true;
}

static void honda_rollback_capture_frame(
    SubGhzProtocolDecoderHondaRollback* instance,
    const uint8_t* frame) {
    if(instance->capture_disabled) return;
    bool valid = false;
    if(instance->capture_phase == 1U && !(frame[3] & 2U)) {
        memcpy(instance->first_frame, frame, 17U);
        valid = true;
    } else if(instance->capture_phase == 3U && (frame[3] & 2U)) {
        valid = honda_rollback_pair(instance->first_frame, frame);
    }
    if(valid && honda_rollback_capture_add(instance, false)) {
        if(++instance->capture_phase == 4U) {
            instance->press = true;
            instance->base.protocol = &subghz_protocol_honda_rollback;
            instance->capture_phase = 0;
        }
    } else {
        instance->capture_phase = 0;
    }
}

static bool honda_rollback_decode_from(
    SubGhzProtocolDecoderHondaRollback* instance,
    uint16_t start,
    uint16_t preamble_start,
    bool terminal_level) {
    // The boundary contributes at most one observed chip: either the final
    // Manchester half-bit, or the first constant-tone guard chip. No suffix.
    const uint16_t remaining = instance->symbol_count - start;
    if(remaining < 2U * HONDA_ROLLBACK_BITS || remaining > 2U * HONDA_ROLLBACK_BITS + 1U)
        return false;
    uint8_t frame[HONDA_ROLLBACK_BYTES] = {0};
    uint16_t bits = 0;
    for(uint16_t i = start; i + 1U < instance->symbol_count; i += 2U) {
        const uint8_t a = honda_rollback_symbol(instance, i);
        if(a == honda_rollback_symbol(instance, i + 1U)) break;
        // Reject a longer valid Manchester sequence instead of accepting a prefix.
        if(bits >= HONDA_ROLLBACK_BITS) return false;
        if(a) frame[bits / 8U] |= 1U << (7U - (bits % 8U));
        bits++;
    }
    if(bits != HONDA_ROLLBACK_BITS) return false;
    const bool inverted = frame[0] == 0x93U;
    // IQ shows a high guard in canonical polarity; RAW may invert both tones.
    if(terminal_level == inverted) return false;
    if(inverted) {
        for(size_t i = 0; i < HONDA_ROLLBACK_BYTES; i++)
            frame[i] = ~frame[i];
    }
    if(!honda_rollback_valid(frame)) return false;
    instance->frame_start = start;
    instance->preamble_start = preamble_start;
    honda_rollback_set_frame(instance, frame);
    honda_rollback_capture_frame(instance, frame);
    const bool mid_pair = instance->capture_phase == 2U && !instance->capture_disabled;
    if(instance->base.callback && !mid_pair) {
        instance->in_callback = true;
        instance->base.callback(&instance->base, instance->base.context);
        instance->in_callback = false;
    }
    return true;
}

static bool
    honda_rollback_header_from(const SubGhzProtocolDecoderHondaRollback* instance, uint16_t start) {
    if((uint32_t)instance->symbol_count < (uint32_t)start + 16U) return false;
    uint8_t header = 0;
    for(uint16_t i = start; i < start + 16U; i += 2U) {
        const uint8_t level = honda_rollback_symbol(instance, i);
        if(level == honda_rollback_symbol(instance, i + 1U)) return false;
        header = (header << 1U) | level;
    }
    return header == 0x6CU || header == 0x93U;
}

static bool
    honda_rollback_try_decode(SubGhzProtocolDecoderHondaRollback* instance, bool terminal_level) {
    if(instance->overflow) return false;
    uint16_t run_start = 0;
    for(uint16_t i = 1; i < instance->symbol_count; i++) {
        if(honda_rollback_symbol(instance, i) != honda_rollback_symbol(instance, i - 1U)) continue;
        if((uint32_t)i - run_start >= HONDA_ROLLBACK_PREAMBLE_MIN + 2U) {
            uint16_t cursor = i;
            while(cursor + 1U < instance->symbol_count &&
                  honda_rollback_symbol(instance, cursor) ==
                      honda_rollback_symbol(instance, cursor + 1U)) {
                cursor++;
            }
            // The preceding complete 01 pair is the leading zero of the
            // byte-aligned 6C word. It is observed preamble/header data, not padding.
            if(cursor >= 2U && honda_rollback_header_from(instance, cursor - 2U)) {
                // Search through acquisition noise until a clean preamble and
                // Honda header lock. Once locked, never salvage a later word
                // from inside this malformed or overlong data window.
                return honda_rollback_decode_from(
                    instance, cursor - 2U, run_start, terminal_level);
            }
        }
        run_start = i;
    }
    return false;
}

static void* honda_rollback_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderHondaRollback* instance =
        calloc(1, sizeof(SubGhzProtocolDecoderHondaRollback));
    furi_check(instance);
    instance->base.protocol = &subghz_protocol_honda_rollback;
    instance->generic.protocol_name = SUBGHZ_PROTOCOL_HONDA_ROLLBACK_NAME;
    return instance;
}

static void honda_rollback_free(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderHondaRollback* instance = context;
    free(instance);
}

static void honda_rollback_window_reset(SubGhzProtocolDecoderHondaRollback* instance) {
    instance->symbol_count = 0;
    instance->overflow = false;
    instance->have_level = false;
    instance->raw_count = instance->leading = instance->short_run = 0;
    instance->raw_overflow = instance->raw_sync = false;
}

static void honda_rollback_reset(void* context) {
    SubGhzProtocolDecoderHondaRollback* instance = context;
    honda_rollback_window_reset(instance);
    if(instance->in_callback) return;
    instance->capture_phase = 0;
}

static void honda_rollback_feed(void* context, bool level, uint32_t duration) {
    furi_check(context);
    SubGhzProtocolDecoderHondaRollback* instance = context;
    const uint32_t start = instance->clock;
    instance->clock += duration;
    if(instance->have_level && instance->last_level == level) {
        honda_rollback_window_reset(instance);
        instance->capture_phase = 0;
        return;
    }
    instance->have_level = true;
    instance->last_level = level;
    if(!instance->capture_disabled) {
        if(!instance->raw_count) {
            instance->raw_start = start;
            if(instance->leading) {
                instance->raw[instance->raw_count++] = instance->leading;
                instance->raw_start -= instance->leading & 0x7FFFU;
                instance->raw_sync = true;
            }
        }
        if(duration < 2U || duration > 2000U)
            instance->raw_overflow = true;
        else {
            if(instance->raw_count == HONDA_ROLLBACK_REPLAY_MAX) {
                instance->raw_start += instance->raw[0] & 0x7FFFU;
                memmove(
                    instance->raw,
                    instance->raw + 1U,
                    (HONDA_ROLLBACK_REPLAY_MAX - 1U) * sizeof(uint16_t));
                instance->raw_count--;
                instance->raw_sync = false;
            }
            instance->raw[instance->raw_count++] = duration | (level ? 0x8000U : 0U);
        }
    }
    if(duration >= HONDA_ROLLBACK_SHORT - HONDA_ROLLBACK_DELTA &&
       duration <= HONDA_ROLLBACK_SHORT + HONDA_ROLLBACK_DELTA) {
        if(!instance->short_run) {
            instance->train_start = start;
            instance->train_elapsed = 0;
            instance->train_first_level = level;
        }
        if(instance->short_run < HONDA_ROLLBACK_REPLAY_MAX) instance->short_run++;
        instance->train_elapsed += duration;
        honda_rollback_add_symbol(instance, level);
    } else if(
        duration >= HONDA_ROLLBACK_LONG - HONDA_ROLLBACK_DELTA &&
        duration <= HONDA_ROLLBACK_LONG + HONDA_ROLLBACK_DELTA) {
        instance->short_run = 0;
        honda_rollback_add_symbol(instance, level);
        honda_rollback_add_symbol(instance, level);
    } else {
        instance->boundary_duration = duration;
        const bool terminal = duration >= 3U * HONDA_ROLLBACK_SHORT;
        if(terminal) honda_rollback_add_symbol(instance, level);
        const bool decoded = terminal && honda_rollback_try_decode(instance, level);
        if(!decoded && !instance->capture_disabled && instance->short_run >= 250U) {
            instance->capture_phase = honda_rollback_capture_add(instance, true) ?
                                          (instance->capture_phase == 2U ? 3U : 1U) :
                                          0U;
        }
        honda_rollback_window_reset(instance);
        if(duration >= 189U && duration <= 2000U)
            instance->leading = duration | (level ? 0x8000U : 0U);
    }
}

static uint8_t honda_rollback_hash(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderHondaRollback* instance = context;
    uint32_t hash = 2166136261U;
    for(size_t i = 0; i < HONDA_ROLLBACK_BYTES; i++)
        hash = (hash ^ instance->frame[i]) * 16777619U;
    return (uint8_t)(hash ^ (hash >> 8U) ^ (hash >> 16U) ^ (hash >> 24U));
}

static SubGhzProtocolStatus
    honda_rollback_serialize(void* context, FlipperFormat* format, SubGhzRadioPreset* preset) {
    furi_check(context);
    SubGhzProtocolDecoderHondaRollback* instance = context;
    if(!instance->have_frame) return SubGhzProtocolStatusError;
    if(!subghz_block_generic_serialize_preset(format, preset)) {
        return SubGhzProtocolStatusErrorParserPreset;
    }
    const uint32_t bits = HONDA_ROLLBACK_BITS;
    const uint32_t cnt = ((uint32_t)instance->frame[10] << 8) | instance->frame[11];
    if(!flipper_format_write_string_cstr(format, "Protocol", SUBGHZ_PROTOCOL_HONDA_ROLLBACK_NAME) ||
       !flipper_format_write_uint32(format, "Bit", &bits, 1) ||
       !flipper_format_write_hex(format, "Key", instance->frame, 8) ||
       !flipper_format_write_hex(format, "Frame", instance->frame, HONDA_ROLLBACK_BYTES) ||
       !flipper_format_write_uint32(format, "Cnt", &cnt, 1) ||
       !flipper_format_write_string_cstr(
           format, "Field_Status", "ID22/counter/CRC/start/RF bounds provisional")) {
        return SubGhzProtocolStatusErrorParserOthers;
    }
    if(instance->press) {
        const uint32_t version = 2;
        const bool saved = flipper_format_write_hex(format, "Frame1", instance->first_frame, 17) &&
                           flipper_format_write_hex(format, "Frame2", instance->frame, 17) &&
                           flipper_format_write_uint32(format, "Press_Version", &version, 1) &&
                           flipper_format_write_uint32(
                               format, "Timing", (const uint32_t*)instance->timing, 20U) &&
                           flipper_format_write_uint32(format, "Gaps", instance->gaps, 3U);
        if(!saved) return SubGhzProtocolStatusErrorParserOthers;
    }
    return SubGhzProtocolStatusOk;
}

static bool
    honda_rollback_read_hex(FlipperFormat* format, const char* name, uint8_t* data, uint16_t size) {
    uint32_t count = 0;
    flipper_format_rewind(format);
    if(!flipper_format_get_value_count(format, name, &count) || count != size) return false;
    flipper_format_rewind(format);
    return flipper_format_read_hex(format, name, data, size);
}

static SubGhzProtocolStatus honda_rollback_deserialize(void* context, FlipperFormat* format) {
    furi_check(context);
    SubGhzProtocolDecoderHondaRollback* instance = context;
    FuriString* name = furi_string_alloc();
    flipper_format_rewind(format);
    const bool matching = flipper_format_read_string(format, "Protocol", name) &&
                          !strcmp(furi_string_get_cstr(name), SUBGHZ_PROTOCOL_HONDA_ROLLBACK_NAME);
    furi_string_free(name);
    if(!matching) return SubGhzProtocolStatusErrorParserProtocolName;
    uint32_t bits = 0;
    flipper_format_rewind(format);
    if(!flipper_format_read_uint32(format, "Bit", &bits, 1)) {
        return SubGhzProtocolStatusErrorParserBitCount;
    }
    if(bits != HONDA_ROLLBACK_BITS && bits != 135U) return SubGhzProtocolStatusErrorValueBitCount;
    uint8_t frame[HONDA_ROLLBACK_BYTES];
    uint8_t key[8];
    if(!honda_rollback_read_hex(format, "Frame", frame, sizeof(frame)) ||
       !honda_rollback_read_hex(format, "Key", key, sizeof(key)) ||
       memcmp(key, frame, sizeof(key))) {
        return SubGhzProtocolStatusErrorParserKey;
    }
    if(bits == 135U) {
        if(frame[0] != 0xD8U || (frame[16] & 1U)) return SubGhzProtocolStatusErrorParserKey;
        uint8_t carry = 0;
        for(size_t i = 0; i < HONDA_ROLLBACK_BYTES; i++) {
            const uint8_t next = (frame[i] & 1U) << 7U;
            frame[i] = (frame[i] >> 1U) | carry;
            carry = next;
        }
    }
    if(!honda_rollback_valid(frame)) return SubGhzProtocolStatusErrorParserKey;
    uint32_t version = 0, count = 0;
    flipper_format_rewind(format);
    const bool have_version = flipper_format_get_value_count(format, "Press_Version", &count);
    if(have_version) {
        flipper_format_rewind(format);
        if(count != 1U || !flipper_format_read_uint32(format, "Press_Version", &version, 1))
            return SubGhzProtocolStatusErrorParserOthers;
    }
    bool press = have_version && version == 2U;
    HondaRollbackTiming timing[4] = {0};
    uint32_t gaps[3] = {0};
    uint8_t first_frame[17], second_frame[17];
    if(press) {
        flipper_format_rewind(format);
        if(!flipper_format_get_value_count(format, "Timing", &count) || count != 20U)
            return SubGhzProtocolStatusErrorParserOthers;
        flipper_format_rewind(format);
        if(!flipper_format_read_uint32(format, "Timing", (uint32_t*)timing, 20U))
            return SubGhzProtocolStatusErrorParserOthers;
        flipper_format_rewind(format);
        if(!flipper_format_get_value_count(format, "Gaps", &count) || count != 3U)
            return SubGhzProtocolStatusErrorParserOthers;
        flipper_format_rewind(format);
        if(!flipper_format_read_uint32(format, "Gaps", gaps, 3U))
            return SubGhzProtocolStatusErrorParserOthers;
        for(unsigned i = 0; i < 4U; i++) {
            const HondaRollbackTiming* t = &timing[i];
            if(!honda_rollback_timing_valid(t, i % 2U))
                return SubGhzProtocolStatusErrorParserOthers;
        }
        for(unsigned i = 0; i < 3U; i++)
            if(gaps[i] < 2U || gaps[i] > 1000000U) return SubGhzProtocolStatusErrorParserOthers;
        if(!honda_rollback_read_hex(format, "Frame1", first_frame, 17) ||
           !honda_rollback_read_hex(format, "Frame2", second_frame, 17) ||
           !honda_rollback_valid(first_frame) || !honda_rollback_pair(first_frame, frame) ||
           memcmp(second_frame, frame, 17))
            return SubGhzProtocolStatusErrorParserKey;
    } else if(have_version && version != 1U) {
        return SubGhzProtocolStatusErrorParserOthers;
    }
    honda_rollback_reset(instance);
    honda_rollback_set_frame(instance, frame);
    instance->press = press;
    if(press) {
        memcpy(instance->first_frame, first_frame, 17);
        memcpy(instance->timing, timing, sizeof(timing));
        memcpy(instance->gaps, gaps, sizeof(gaps));
        instance->base.protocol = &subghz_protocol_honda_rollback;
    }
    return SubGhzProtocolStatusOk;
}

typedef struct {
    uint32_t id_candidate;
    uint32_t static_data;
    uint32_t opaque_data;
    uint16_t counter_candidate;
    uint8_t flags;
} HondaRollbackFields;

static HondaRollbackFields honda_rollback_parse_fields(const uint8_t* frame) {
    return (HondaRollbackFields){
        .id_candidate = ((uint32_t)frame[1] << 14U) | ((uint32_t)frame[2] << 6U) |
                        (frame[3] >> 2U),
        .static_data = ((uint32_t)frame[4] << 24U) | ((uint32_t)frame[5] << 16U) |
                       ((uint32_t)frame[6] << 8U) | frame[7],
        .opaque_data = ((uint32_t)frame[12] << 24U) | ((uint32_t)frame[13] << 16U) |
                       ((uint32_t)frame[14] << 8U) | frame[15],
        .counter_candidate = ((uint16_t)frame[10] << 8U) | frame[11],
        .flags = frame[3] & 3U,
    };
}

static void honda_rollback_get_string(void* context, FuriString* output) {
    furi_check(context);
    SubGhzProtocolDecoderHondaRollback* instance = context;
    const uint8_t* frame = instance->frame;
    const HondaRollbackFields fields = honda_rollback_parse_fields(frame);
    const char* command = frame[8] == 0x21U ? "Lock" : frame[8] == 0x22U ? "Unlock" : "Unknown";
    furi_string_cat_printf(
        output,
        "Honda RB 136bit\r\n"
        "Sn:%08lX Cnt:%04X\r\n"
        "Btn:%02X [%s] CRC8:OK\r\n"
        "Pair:%s Var:%s Unk:%u\r\n",
        (unsigned long)fields.static_data,
        fields.counter_candidate,
        frame[8],
        command,
        instance->press ? "OK" : "incomplete",
        instance->press             ? "0>1" :
        ((fields.flags >> 1U) & 1U) ? "1" :
                                      "0",
        fields.flags & 1U);
}

typedef struct {
    uint8_t first_frame[17];
    uint8_t frame[17];
    HondaRollbackTiming timing[4];
    uint32_t gaps[3];
} HondaRollbackStoredPress;

typedef struct {
    uint8_t frame1[5 * 17];
    uint8_t frame2[5 * 17];
    uint32_t timing[5 * 20];
    uint32_t gaps[5 * 3];
} HondaRollbackSeqImage;

typedef struct {
    SubGhzProtocolEncoderBase base;
    SubGhzProtocolBlockEncoder encoder;
    HondaRollbackStoredPress stored[5];
    uint32_t header_gaps[4];
    uint32_t header_word;
    size_t upload_max;
    uint8_t stored_count;
    bool sequence, overflow;
} SubGhzProtocolEncoderHondaRollback;
SUBGHZ_ASSERT_ENCODER_COMMON_LAYOUT(SubGhzProtocolEncoderHondaRollback);

static void* honda_rollback_encoder_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolEncoderHondaRollback* instance =
        calloc(1, sizeof(SubGhzProtocolEncoderHondaRollback));
    furi_check(instance);
    instance->base.protocol = &subghz_protocol_honda_rollback;
    return instance;
}

static void honda_rollback_encoder_free(void* context) {
    furi_check(context);
    SubGhzProtocolEncoderHondaRollback* instance = context;
    free(instance->encoder.upload);
    free(instance);
}

static void honda_rollback_encoder_stop(void* context) {
    furi_check(context);
    SubGhzProtocolEncoderHondaRollback* instance = context;
    instance->encoder.is_running = false;
}

static uint32_t honda_rollback_te_sum(const HondaRollbackTiming* timing) {
    uint32_t te = 0;
    for(unsigned i = 0; i < 4U; i++)
        te += timing[i].te_q8;
    return te;
}

static uint32_t honda_rollback_c8_gap(uint32_t te, unsigned index) {
    static const uint32_t samples[4] = {344253U, 324327U, 327833U, 351650U};
    return (uint32_t)(((uint64_t)samples[index] * te * 5U + 162816U) / 325632U);
}

static uint16_t honda_rollback_counter(const uint8_t* frame) {
    return ((uint16_t)frame[10] << 8U) | frame[11];
}

static size_t honda_rollback_press_capacity(const HondaRollbackTiming* timing) {
    size_t capacity = 9U;
    for(unsigned i = 0; i < 4U; i++)
        capacity += timing[i].chips + (i % 2U ? 272U : 0U) + 2U;
    return capacity;
}

static bool honda_rollback_press_record_ok(const HondaRollbackStoredPress* press) {
    if(!honda_rollback_valid(press->first_frame) || !honda_rollback_valid(press->frame) ||
       !honda_rollback_pair(press->first_frame, press->frame))
        return false;
    for(unsigned i = 0; i < 4U; i++)
        if(!honda_rollback_timing_valid(&press->timing[i], i % 2U)) return false;
    for(unsigned i = 0; i < 3U; i++)
        if(press->gaps[i] < 2U || press->gaps[i] > 1000000U) return false;
    return true;
}

static bool honda_rollback_gap_ok(uint32_t gap) {
    return gap >= 10000U && gap <= 2000000U;
}

static bool honda_rollback_store_decoder(
    SubGhzProtocolEncoderHondaRollback* instance,
    const SubGhzProtocolDecoderHondaRollback* decoder,
    uint32_t presses) {
    if(!honda_rollback_pair(decoder->first_frame, decoder->frame)) return false;
    HondaRollbackStoredPress* press = &instance->stored[0];
    memcpy(press->first_frame, decoder->first_frame, 17);
    memcpy(press->frame, decoder->frame, 17);
    memcpy(press->timing, decoder->timing, sizeof(press->timing));
    memcpy(press->gaps, decoder->gaps, sizeof(press->gaps));
    instance->stored_count = 1U;
    instance->sequence = false;
    instance->header_word = presses;
    const uint32_t te = honda_rollback_te_sum(press->timing);
    for(unsigned i = 0; i < 4U; i++)
        instance->header_gaps[i] = honda_rollback_c8_gap(te, i);
    if(presses == 1U) return true;
    for(unsigned i = 0; i < 4U; i++)
        if(!honda_rollback_gap_ok(instance->header_gaps[i])) return false;
    return true;
}

static void honda_rollback_emit(
    SubGhzProtocolEncoderHondaRollback* instance,
    bool level,
    uint32_t duration) {
    if(!duration || instance->overflow) return;
    SubGhzProtocolBlockEncoder* encoder = &instance->encoder;
    if(encoder->size_upload > 1U) {
        LevelDuration* previous = &encoder->upload[encoder->size_upload - 1U];
        if(!level_duration_is_reset(*previous) && !level_duration_is_wait(*previous) &&
           level_duration_get_level(*previous) == level) {
            *previous =
                level_duration_make(level, level_duration_get_duration(*previous) + duration);
            return;
        }
    }
    if(encoder->size_upload >= instance->upload_max) {
        instance->overflow = true;
        return;
    }
    encoder->upload[encoder->size_upload++] = level_duration_make(level, duration);
}

static void honda_rollback_write_header(SubGhzProtocolEncoderHondaRollback* instance) {
    SubGhzProtocolBlockEncoder* encoder = &instance->encoder;
    encoder->size_upload = 0;
    const bool multi = instance->header_word > 1U;
    if((multi ? 6U : 1U) > instance->upload_max) {
        instance->overflow = true;
        return;
    }
    encoder->upload[encoder->size_upload++] =
        (LevelDuration){.level = LEVEL_DURATION_WAIT, .duration = SUBGHZ_CAPTURED_PRESS_MARKER};
    if(!multi) return;
    encoder->upload[encoder->size_upload++] =
        (LevelDuration){.level = LEVEL_DURATION_WAIT, .duration = instance->header_word};
    for(unsigned i = 0; i < 4U; i++) {
        encoder->upload[encoder->size_upload++] =
            (LevelDuration){.level = LEVEL_DURATION_WAIT, .duration = instance->header_gaps[i]};
    }
}

static bool honda_rollback_append_bursts(
    SubGhzProtocolEncoderHondaRollback* instance,
    const HondaRollbackStoredPress* press) {
    SubGhzProtocolBlockEncoder* encoder = &instance->encoder;
    const size_t begin = encoder->size_upload;
    for(unsigned burst = 0; burst < 4U; burst++) {
        const HondaRollbackTiming* t = &press->timing[burst];
        const bool data = burst % 2U;
        if(burst) {
            if(encoder->size_upload >= instance->upload_max) {
                instance->overflow = true;
                return false;
            }
            encoder->upload[encoder->size_upload++] = (LevelDuration){
                .level = LEVEL_DURATION_RESET, .duration = press->gaps[burst - 1U]};
        }
        honda_rollback_emit(instance, !(t->flags & 1U), t->prefix);
        uint32_t fraction = 128U;
        for(unsigned chip = 0; chip < t->chips + (data ? 272U : 0U); chip++) {
            bool level;
            if(chip < t->chips)
                level = (t->flags & 1U) ^ (chip & 1U);
            else {
                const unsigned bit = (chip - t->chips) / 2U;
                const uint8_t* frame = burst == 1U ? press->first_frame : press->frame;
                level = ((frame[bit / 8U] >> (7U - bit % 8U)) & 1U) ^ ((chip - t->chips) & 1U) ^
                        ((t->flags >> 1U) & 1U);
            }
            fraction += t->te_q8;
            honda_rollback_emit(instance, level, fraction >> 8U);
            fraction &= 255U;
        }
        const bool end_level = data ? !((t->flags >> 1U) & 1U) :
                                      ((t->flags & 1U) ^ (t->chips & 1U));
        honda_rollback_emit(instance, end_level, t->suffix);
    }
    if(instance->overflow) return false;
    uint32_t total = 0;
    for(size_t i = begin; i < encoder->size_upload; i++)
        total += level_duration_get_duration(encoder->upload[i]);
    return total <= 3000000U;
}

static void honda_rollback_upload_clear(SubGhzProtocolEncoderHondaRollback* instance) {
    free(instance->encoder.upload);
    instance->encoder.upload = NULL;
    instance->encoder.size_upload = 0;
    instance->encoder.is_running = false;
}

static bool honda_rollback_load_upload(SubGhzProtocolEncoderHondaRollback* instance) {
    size_t capacity = 0;
    for(uint8_t i = 0; i < instance->stored_count; i++) {
        const size_t need = honda_rollback_press_capacity(instance->stored[i].timing);
        if(need > capacity) capacity = need;
    }
    instance->upload_max = capacity;
    instance->overflow = false;
    instance->encoder.upload = malloc(capacity * sizeof(LevelDuration));
    if(!instance->encoder.upload) return false;
    honda_rollback_write_header(instance);
    if(instance->overflow || !honda_rollback_append_bursts(instance, &instance->stored[0])) {
        honda_rollback_upload_clear(instance);
        return false;
    }
    instance->encoder.is_running = true;
    return true;
}

bool honda_rollback_sequence_reload(
    void* context,
    uint8_t index,
    const LevelDuration** data,
    size_t* count) {
    furi_check(context);
    furi_check(data);
    furi_check(count);
    SubGhzProtocolEncoderHondaRollback* instance = context;
    if(!instance->sequence || !instance->encoder.upload || index >= instance->stored_count)
        return false;
    instance->overflow = false;
    honda_rollback_write_header(instance);
    if(instance->overflow || !honda_rollback_append_bursts(instance, &instance->stored[index]))
        return false;
    instance->encoder.is_running = true;
    *data = instance->encoder.upload;
    *count = instance->encoder.size_upload;
    return true;
}

static int honda_rollback_take_sequence(
    FlipperFormat* format,
    SubGhzProtocolEncoderHondaRollback* instance) {
    uint32_t fields = 0, presses = 0;
    flipper_format_rewind(format);
    if(!flipper_format_get_value_count(format, "Seq_Count", &fields)) return 0;
    flipper_format_rewind(format);
    if(fields != 1U || !flipper_format_read_uint32(format, "Seq_Count", &presses, 1) ||
       presses < 2U || presses > 5U)
        return -1;

    HondaRollbackSeqImage* image = malloc(sizeof(HondaRollbackSeqImage));
    if(!image) return -1;
    bool ok = true;
    uint32_t count = 0;
    flipper_format_rewind(format);
    ok = flipper_format_get_value_count(format, "Seq_Frame1", &count) && count == 17U * presses;
    flipper_format_rewind(format);
    ok = ok &&
         flipper_format_read_hex(format, "Seq_Frame1", image->frame1, (uint16_t)(17U * presses));
    flipper_format_rewind(format);
    ok = ok && flipper_format_get_value_count(format, "Seq_Frame2", &count) &&
         count == 17U * presses;
    flipper_format_rewind(format);
    ok = ok &&
         flipper_format_read_hex(format, "Seq_Frame2", image->frame2, (uint16_t)(17U * presses));
    flipper_format_rewind(format);
    ok = ok && flipper_format_get_value_count(format, "Seq_Timing", &count) &&
         count == 20U * presses;
    flipper_format_rewind(format);
    ok = ok && flipper_format_read_uint32(
                   format, "Seq_Timing", image->timing, (uint16_t)(20U * presses));
    flipper_format_rewind(format);
    ok = ok && flipper_format_get_value_count(format, "Seq_Gaps", &count) && count == 3U * presses;
    flipper_format_rewind(format);
    ok = ok &&
         flipper_format_read_uint32(format, "Seq_Gaps", image->gaps, (uint16_t)(3U * presses));
    if(ok) {
        for(uint32_t i = 0; i < presses; i++) {
            HondaRollbackStoredPress* press = &instance->stored[i];
            memcpy(press->first_frame, image->frame1 + 17U * i, 17);
            memcpy(press->frame, image->frame2 + 17U * i, 17);
            memcpy(press->timing, image->timing + 20U * i, sizeof(press->timing));
            memcpy(press->gaps, image->gaps + 3U * i, sizeof(press->gaps));
            if(!honda_rollback_press_record_ok(press)) ok = false;
            if(i && (memcmp(instance->stored[i - 1U].frame + 4, press->frame + 4, 4) ||
                     honda_rollback_counter(press->frame) !=
                         (uint16_t)(honda_rollback_counter(instance->stored[i - 1U].frame) + 1U)))
                ok = false;
        }
    }
    free(image);
    if(!ok) return -1;

    instance->stored_count = (uint8_t)presses;
    instance->sequence = true;
    instance->header_word = presses | HONDA_ROLLBACK_SEQUENCE_FLAG;
    uint32_t last = 0;
    for(unsigned i = 0; i < 4U; i++) {
        if(i + 1U < presses) {
            last = honda_rollback_c8_gap(honda_rollback_te_sum(instance->stored[i].timing), i);
            if(!honda_rollback_gap_ok(last)) {
                instance->sequence = false;
                instance->stored_count = 0;
                return -1;
            }
        }
        instance->header_gaps[i] = last;
    }
    return 1;
}

static SubGhzProtocolStatus
    honda_rollback_encoder_deserialize(void* context, FlipperFormat* format) {
    furi_check(context);
    SubGhzProtocolEncoderHondaRollback* instance = context;
    instance->encoder.is_running = false;
    instance->encoder.front = 0;
    instance->encoder.size_upload = 0;
    instance->sequence = false;
    instance->stored_count = 0;
    instance->header_word = 1U;
    instance->overflow = false;
    free(instance->encoder.upload);
    instance->encoder.upload = NULL;
    SubGhzProtocolDecoderHondaRollback* decoder = honda_rollback_alloc(NULL);
    SubGhzProtocolStatus status = honda_rollback_deserialize(decoder, format);
    if(status == SubGhzProtocolStatusOk) {
        status = SubGhzProtocolStatusErrorEncoderGetUpload;
        uint32_t repeat = 1;
        uint32_t repeat_count = 0;
        flipper_format_rewind(format);
        if(flipper_format_get_value_count(format, "Repeat", &repeat_count)) {
            flipper_format_rewind(format);
            if(repeat_count != 1U || !flipper_format_read_uint32(format, "Repeat", &repeat, 1)) {
                repeat = 0;
            }
        }
        uint32_t presses = 1U, count = 0;
        flipper_format_rewind(format);
        if(flipper_format_get_value_count(format, "Press_Count", &count)) {
            flipper_format_rewind(format);
            if(count != 1U || !flipper_format_read_uint32(format, "Press_Count", &presses, 1))
                presses = 0;
        }
        if(decoder->press) {
            const int seq = honda_rollback_take_sequence(format, instance);
            bool loaded = false;
            if(seq > 0) {
                loaded = honda_rollback_load_upload(instance);
            } else if(
                seq == 0 && repeat == 1U &&
                (presses == 1U || presses == 2U || presses == 3U || presses == 5U) &&
                honda_rollback_store_decoder(instance, decoder, presses)) {
                loaded = honda_rollback_load_upload(instance);
            }
            if(loaded)
                status = SubGhzProtocolStatusOk;
            else {
                instance->sequence = false;
                instance->stored_count = 0;
            }
        }
    }
    honda_rollback_free(decoder);
    return status;
}

static LevelDuration honda_rollback_encoder_yield(void* context) {
    furi_check(context);
    SubGhzProtocolEncoderHondaRollback* instance = context;
    if(!instance->encoder.is_running || instance->encoder.front >= instance->encoder.size_upload) {
        instance->encoder.is_running = false;
        return level_duration_reset();
    }
    if(level_duration_is_wait(instance->encoder.upload[0])) return level_duration_reset();
    return instance->encoder.upload[instance->encoder.front++];
}

static const SubGhzProtocolEncoder honda_rollback_encoder = {
    .alloc = honda_rollback_encoder_alloc,
    .free = honda_rollback_encoder_free,
    .deserialize = honda_rollback_encoder_deserialize,
    .stop = honda_rollback_encoder_stop,
    .yield = honda_rollback_encoder_yield,
};

static const SubGhzProtocolDecoder honda_rollback_decoder = {
    .alloc = honda_rollback_alloc,
    .free = honda_rollback_free,
    .feed = honda_rollback_feed,
    .reset = honda_rollback_reset,
    .get_hash_data = honda_rollback_hash,
    .serialize = honda_rollback_serialize,
    .deserialize = honda_rollback_deserialize,
    .get_string = honda_rollback_get_string,
};

const SubGhzProtocol subghz_protocol_honda_rollback = {
    .name = SUBGHZ_PROTOCOL_HONDA_ROLLBACK_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_FM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Send,
    .decoder = &honda_rollback_decoder,
    .encoder = &honda_rollback_encoder,
};

static const SubGhzProtocol honda_rollback_partial = {
    .name = SUBGHZ_PROTOCOL_HONDA_ROLLBACK_NAME,
    .type = SubGhzProtocolTypeDynamic,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_FM | SubGhzProtocolFlag_Decodable |
            SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Load,
    .decoder = &honda_rollback_decoder,
    .encoder = &honda_rollback_encoder,
};
