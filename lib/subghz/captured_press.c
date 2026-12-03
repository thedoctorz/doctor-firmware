#include <furi.h>
#include <furi_hal.h>
#include <stdatomic.h>
#include <string.h>
#include "captured_press.h"
#include "transmitter.h"
#include <lib/subghz/protocols/honda_rollback.h>

static struct {
    FuriThread* thread;
    const LevelDuration* data;
    size_t count, end;
    volatile size_t cursor;
    bool inverted;
    size_t first;
    uint32_t repeats, gaps[4];
    void* owner;
    bool sequence;
    SubGhzPressDmaStart start;
    bool (*complete)(void);
    void (*stop_dma)(void);
    void (*warm)(void);
    atomic_bool stop;
} press;

bool subghz_captured_press_get(
    void* callback,
    void* context,
    const LevelDuration** data,
    size_t* count) {
    if(callback != subghz_transmitter_yield || !context) return false;
    const SubGhzProtocolEncoderBase* encoder = subghz_transmitter_get_protocol_instance(context);
    if(!encoder || !encoder->protocol || strcmp(encoder->protocol->name, "Honda Rollback"))
        return false;
    return subghz_transmitter_get_upload(context, data, count) && *count &&
           level_duration_is_wait((*data)[0]) &&
           level_duration_get_duration((*data)[0]) == SUBGHZ_CAPTURED_PRESS_MARKER;
}

static LevelDuration captured_press_burst_yield(void* unused) {
    UNUSED(unused);
    if(press.cursor >= press.end) return level_duration_reset();
    const LevelDuration value = press.data[press.cursor++];
    return level_duration_make(
        level_duration_get_level(value) ^ press.inverted, level_duration_get_duration(value));
}

static int32_t captured_press_worker(void* unused) {
    UNUSED(unused);
    const uint32_t ticks = furi_hal_cortex_instructions_per_microsecond();
    uint32_t deadline = 0;
    press.cursor = press.first;
    uint32_t completed = 0;
    press.warm();
    while(press.cursor < press.count && !atomic_load(&press.stop)) {
        press.inverted = !level_duration_get_level(press.data[press.cursor]);
        press.end = press.cursor;
        while(press.end < press.count && !level_duration_is_reset(press.data[press.end]))
            press.end++;
        if(press.end == press.cursor || !press.start(captured_press_burst_yield, NULL, deadline))
            return -1;
        while(!atomic_load(&press.stop) && !press.complete()) {
        }
        const uint32_t off_start = DWT->CYCCNT;
        press.stop_dma();
        press.cursor = press.end;
        if(atomic_load(&press.stop)) break;
        uint32_t gap;
        if(press.cursor == press.count) {
            if(++completed == press.repeats) break;
            gap = press.gaps[completed - 1U];
            if(press.sequence) {
                const LevelDuration* data = NULL;
                size_t count = 0;
                if(!honda_rollback_sequence_reload(
                       press.owner, (uint8_t)completed, &data, &count) ||
                   !data || count < press.first)
                    return -1;
                press.data = data;
                press.count = count;
            }
            press.cursor = press.first;
        } else {
            gap = level_duration_get_duration(press.data[press.cursor++]);
        }
        deadline = off_start + gap * ticks;
        if(!deadline) deadline = 1U;
        press.warm();
    }
    return 0;
}

bool subghz_captured_press_start(
    void* callback,
    void* context,
    SubGhzPressDmaStart start,
    bool (*complete)(void),
    void (*stop_dma)(void),
    void (*warm)(void)) {
    if(press.thread || !subghz_captured_press_get(callback, context, &press.data, &press.count))
        return false;
    press.owner = subghz_transmitter_get_protocol_instance(context);
    press.first = 1U;
    press.repeats = 1U;
    press.sequence = false;
    if(press.count > 1U && level_duration_is_wait(press.data[1])) {
        const uint32_t word = level_duration_get_duration(press.data[1]);
        const bool sequence = (word & HONDA_ROLLBACK_SEQUENCE_FLAG) != 0U;
        const uint32_t repeats = word & 0xFFU;
        const bool repeats_ok = sequence ? repeats >= 2U && repeats <= 5U :
                                           (repeats == 2U || repeats == 3U || repeats == 5U);
        if((word & ~(HONDA_ROLLBACK_SEQUENCE_FLAG | 0xFFU)) != 0U || press.count < 7U ||
           !repeats_ok)
            return false;
        for(unsigned i = 0; i < 4U; i++) {
            if(!level_duration_is_wait(press.data[2U + i])) return false;
            press.gaps[i] = level_duration_get_duration(press.data[2U + i]);
            if(press.gaps[i] < 10000U || press.gaps[i] > 2000000U) return false;
        }
        press.sequence = sequence;
        press.repeats = repeats;
        press.first = 6U;
    }
    press.start = start;
    press.complete = complete;
    press.stop_dma = stop_dma;
    press.warm = warm;
    atomic_store(&press.stop, false);
    press.thread = furi_thread_alloc_ex("HondaPress", 1024, captured_press_worker, NULL);
    furi_thread_set_priority(
        press.thread, press.repeats > 1U ? FuriThreadPriorityNormal : FuriThreadPriorityHigh);
    furi_thread_start(press.thread);
    return true;
}

bool subghz_captured_press_active(void) {
    return press.thread != NULL;
}
bool subghz_captured_press_complete(void) {
    return furi_thread_get_state(press.thread) == FuriThreadStateStopped;
}
void subghz_captured_press_stop(void) {
    atomic_store(&press.stop, true);
    furi_thread_join(press.thread);
    furi_thread_free(press.thread);
    press.thread = NULL;
}

bool subghz_captured_press_inverted(void) {
    return press.thread && press.inverted;
}
