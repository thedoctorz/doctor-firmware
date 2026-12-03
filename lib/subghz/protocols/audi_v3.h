#pragma once

#include "base.h"

#define SUBGHZ_PROTOCOL_AUDI_V3_NAME "Audi V3"

typedef struct SubGhzProtocolDecoderAudiV3 SubGhzProtocolDecoderAudiV3;
typedef struct SubGhzProtocolEncoderAudiV3 SubGhzProtocolEncoderAudiV3;

extern const SubGhzProtocolDecoder subghz_protocol_audi_v3_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_audi_v3_encoder;
extern const SubGhzProtocol subghz_protocol_audi_v3;

void* subghz_protocol_encoder_audi_v3_alloc(SubGhzEnvironment* environment);
SubGhzProtocolStatus
    subghz_protocol_encoder_audi_v3_deserialize(void* context, FlipperFormat* flipper_format);

void* subghz_protocol_decoder_audi_v3_alloc(SubGhzEnvironment* environment);
void subghz_protocol_decoder_audi_v3_reset(void* context);
void subghz_protocol_decoder_audi_v3_feed(void* context, bool level, uint32_t duration);
SubGhzProtocolStatus subghz_protocol_decoder_audi_v3_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);
SubGhzProtocolStatus
    subghz_protocol_decoder_audi_v3_deserialize(void* context, FlipperFormat* flipper_format);
void subghz_protocol_decoder_audi_v3_get_string(void* context, FuriString* output);
