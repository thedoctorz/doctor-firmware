#pragma once

#include "raw.h"

bool subghz_protocol_raw_recording_failed(const SubGhzProtocolDecoderRAW* instance);
bool subghz_protocol_raw_recording_has_gap(const SubGhzProtocolDecoderRAW* instance);
void subghz_protocol_raw_recording_mark_gap(SubGhzProtocolDecoderRAW* instance);
bool subghz_protocol_raw_recording_finish(SubGhzProtocolDecoderRAW* instance);
