#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <lib/toolbox/level_duration.h>

#define SUBGHZ_CAPTURED_PRESS_MARKER 0x483950U

bool subghz_captured_press_get(
    void* callback,
    void* context,
    const LevelDuration** data,
    size_t* count);
typedef bool (
    *SubGhzPressDmaStart)(LevelDuration (*callback)(void*), void* context, uint32_t deadline);
bool subghz_captured_press_start(
    void* callback,
    void* context,
    SubGhzPressDmaStart start,
    bool (*complete)(void),
    void (*stop_dma)(void),
    void (*warm)(void));
bool subghz_captured_press_active(void);
bool subghz_captured_press_inverted(void);
bool subghz_captured_press_complete(void);
void subghz_captured_press_stop(void);
