#pragma once
#include "base.h"

#define SUBGHZ_PROTOCOL_HITAG2_NAME "Hitag2"
extern const SubGhzProtocol subghz_protocol_hitag2;

bool subghz_protocol_hitag2_member(const SubGhzProtocol* protocol);

bool fiat_v1_family_frame(void* context, const uint8_t raw[13], uint8_t variant);
bool renault_v1_family_frame(void* context, const uint8_t raw[13]);
void fiat_v1_family_raw(void* context, uint8_t raw[14]);
void fiat_v2_family_raw(void* context, uint8_t raw[14]);
void renault_v1_family_raw(void* context, uint8_t raw[14]);

bool fiat_v1_family_valid(const uint8_t raw[13]);
bool fiat_v2_family_valid(const uint8_t raw[14]);
bool fiat_v2_family_frame(void* context, const uint8_t raw[14]);

#include <flipper_format/flipper_format.h>

#define SUBGHZ_PROTOCOL_RENAULT_V1_NAME "Renault V1"

#define HITAG2_BF_STATUS_IDLE      0
#define HITAG2_BF_STATUS_RUNNING   1
#define HITAG2_BF_STATUS_FOUND     2
#define HITAG2_BF_STATUS_NOT_FOUND 3
#define HITAG2_BF_STATUS_CANCELLED 4

typedef struct Hitag2BfState Hitag2BfState;
struct Hitag2BfState {
    volatile uint8_t cancel;
    volatile uint32_t progress_current;
    volatile uint8_t status;
    volatile uint32_t progress_total;
    uint8_t frame[11];
    uint8_t iv[4];
    void (*on_done)(void* context);
    void* on_done_ctx;
};

void hitag2_brute_force_run(Hitag2BfState* state);
int32_t hitag2_brute_force_thread_entry(void* arg);
bool hitag2_bf_state_from_flipper_format(Hitag2BfState* state, FlipperFormat* ff);
bool hitag2_bf_needs_bruteforce(FlipperFormat* ff, bool require_hitag2_protocol);
bool hitag2_bf_patch_flipper_format_on_success(FlipperFormat* ff, const Hitag2BfState* state);
bool hitag2_bf_patch_flipper_format_on_miss(FlipperFormat* ff);
typedef enum {
    Hitag2EpochKindRenault = 0,
    Hitag2EpochKindFiat = 1,
} Hitag2EpochKind;

typedef struct Hitag2EpochState Hitag2EpochState;
struct Hitag2EpochState {
    volatile uint8_t cancel;
    volatile uint32_t progress_current;
    volatile uint8_t status;
    volatile uint32_t progress_total;
    uint8_t kind;
    uint32_t uid;
    uint8_t button;
    uint16_t control;
    uint32_t hop;
    uint8_t key[6];
    uint32_t anchor;
    uint32_t epoch;
    void (*on_done)(void* context);
    void* on_done_ctx;
};

bool hitag2_epoch_needs_sync(FlipperFormat* ff);
bool hitag2_epoch_state_from_flipper_format(Hitag2EpochState* state, FlipperFormat* ff);
void hitag2_epoch_search_run(Hitag2EpochState* state);
int32_t hitag2_epoch_search_thread_entry(void* arg);
bool hitag2_epoch_patch_flipper_format_on_success(FlipperFormat* ff, const Hitag2EpochState* state);

bool renault_v1_flipper_needs_hitag2_key(FlipperFormat* flipper_format);
bool renault_v1_flipper_parse_hitag2_key_text(const char* text, uint8_t key[6]);
bool renault_v1_flipper_write_hitag2_key(FlipperFormat* flipper_format, const uint8_t key[6]);
bool renault_v1_flipper_accept_hitag2_key(FlipperFormat* flipper_format, const uint8_t key[6]);

typedef struct SubGhzProtocolDecoderHitag2 SubGhzProtocolDecoderHitag2;
typedef struct SubGhzProtocolEncoderHitag2 SubGhzProtocolEncoderHitag2;

extern const SubGhzProtocolDecoder subghz_protocol_hitag2_decoder;
extern const SubGhzProtocolEncoder subghz_protocol_hitag2_encoder;
extern const SubGhzProtocol subghz_protocol_renault_v1;

void* subghz_protocol_encoder_hitag2_alloc(SubGhzEnvironment* environment);
void subghz_protocol_encoder_hitag2_free(void* context);
SubGhzProtocolStatus
    subghz_protocol_encoder_hitag2_deserialize(void* context, FlipperFormat* flipper_format);
void subghz_protocol_encoder_hitag2_stop(void* context);
LevelDuration subghz_protocol_encoder_hitag2_yield(void* context);

void* subghz_protocol_decoder_hitag2_alloc(SubGhzEnvironment* environment);
void subghz_protocol_decoder_hitag2_free(void* context);
void subghz_protocol_decoder_hitag2_reset(void* context);
SubGhzProtocolStatus subghz_protocol_decoder_hitag2_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);
SubGhzProtocolStatus
    subghz_protocol_decoder_hitag2_deserialize(void* context, FlipperFormat* flipper_format);
void subghz_protocol_decoder_hitag2_get_string(void* context, FuriString* output);

#define SUBGHZ_PROTOCOL_FIAT_V1_NAME "Fiat V1"

typedef struct SubGhzProtocolDecoderFiatV1 SubGhzProtocolDecoderFiatV1;
typedef struct SubGhzProtocolEncoderFiatV1 SubGhzProtocolEncoderFiatV1;

extern const SubGhzProtocol subghz_protocol_fiat_v1;

void* subghz_protocol_decoder_fiat_v1_alloc(SubGhzEnvironment* environment);
void subghz_protocol_decoder_fiat_v1_reset(void* context);
uint8_t subghz_protocol_decoder_fiat_v1_get_hash_data(void* context);
SubGhzProtocolStatus subghz_protocol_decoder_fiat_v1_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);
SubGhzProtocolStatus
    subghz_protocol_decoder_fiat_v1_deserialize(void* context, FlipperFormat* flipper_format);
void subghz_protocol_decoder_fiat_v1_get_string(void* context, FuriString* output);

bool fiat_v1_flipper_needs_hitag2_key(FlipperFormat* flipper_format);
bool fiat_v1_flipper_parse_hitag2_key_text(const char* text, uint8_t key[6]);
bool fiat_v1_flipper_write_hitag2_key(FlipperFormat* flipper_format, const uint8_t key[6]);
bool fiat_v1_flipper_accept_hitag2_key(FlipperFormat* flipper_format, const uint8_t key[6]);

void* subghz_protocol_encoder_fiat_v1_alloc(SubGhzEnvironment* environment);
SubGhzProtocolStatus
    subghz_protocol_encoder_fiat_v1_deserialize(void* context, FlipperFormat* flipper_format);

#define SUBGHZ_PROTOCOL_FIAT_V2_NAME "Fiat V2"

typedef struct SubGhzProtocolDecoderFiatV2 SubGhzProtocolDecoderFiatV2;

extern const SubGhzProtocol subghz_protocol_fiat_v2;

void* subghz_protocol_decoder_fiat_v2_alloc(SubGhzEnvironment* environment);
void subghz_protocol_decoder_fiat_v2_free(void* context);
void subghz_protocol_decoder_fiat_v2_reset(void* context);
uint8_t subghz_protocol_decoder_fiat_v2_get_hash_data(void* context);
SubGhzProtocolStatus subghz_protocol_decoder_fiat_v2_serialize(
    void* context,
    FlipperFormat* flipper_format,
    SubGhzRadioPreset* preset);
SubGhzProtocolStatus
    subghz_protocol_decoder_fiat_v2_deserialize(void* context, FlipperFormat* flipper_format);
void subghz_protocol_decoder_fiat_v2_get_string(void* context, FuriString* output);
