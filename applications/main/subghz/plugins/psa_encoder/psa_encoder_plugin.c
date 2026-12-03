#include <flipper_application/flipper_application.h>

#define SUBGHZ_PSA_ENCODER_PLUGIN_BUILD
#include <lib/subghz/protocols/psa.c>

static const SubGhzEncoderPlugin psa_encoder_plugin = {
    .deserialize = psa_encoder_deserialize,
};

static const FlipperAppPluginDescriptor psa_encoder_plugin_descriptor = {
    .appid = "psa_encoder",
    .ep_api_version = SUBGHZ_ENCODER_PLUGIN_API_VERSION,
    .entry_point = &psa_encoder_plugin,
};

const FlipperAppPluginDescriptor* subghz_psa_encoder_plugin_ep(void) {
    return &psa_encoder_plugin_descriptor;
}
