#pragma once

#include "base.h"
#include <lib/toolbox/level_duration.h>

#define SUBGHZ_PROTOCOL_HONDA_ROLLBACK_NAME "Honda Rollback"
#define HONDA_ROLLBACK_SEQUENCE_FLAG        0x100U

extern const SubGhzProtocol subghz_protocol_honda_rollback;

bool honda_rollback_sequence_reload(
    void* encoder,
    uint8_t index,
    const LevelDuration** data,
    size_t* count);
