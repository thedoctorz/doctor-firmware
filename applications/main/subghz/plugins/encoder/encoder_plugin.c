#include <flipper_application/flipper_application.h>
#include <lib/subghz/blocks/custom_btn_i.h>
#define SUBGHZ_ENCODER_PLUGIN_BUILD
#include <lib/subghz/encoder_plugin.h>

#define ENCODER_SOURCE_IMPL(source) <lib/subghz/protocols/source.c>
#define ENCODER_SOURCE(source)      ENCODER_SOURCE_IMPL(source)
#define ENCODER_STRING_IMPL(value)  #value
#define ENCODER_STRING(value)       ENCODER_STRING_IMPL(value)

static const SubGhzEncoderPluginHost* encoder_host;

#define subghz_custom_btn_set_original(button) encoder_host->set_original_button(button)
#define subghz_custom_btn_set_max(button)      encoder_host->set_max_button(button)

#include ENCODER_SOURCE(SUBGHZ_ENCODER_SOURCE)

static SubGhzProtocolStatus
    encoder_deserialize(void* context, FlipperFormat* format, const SubGhzEncoderPluginHost* host) {
    encoder_host = host;
    const SubGhzProtocolStatus status = SUBGHZ_ENCODER_DESERIALIZE(context, format);
    encoder_host = NULL;
    return status;
}

static const SubGhzEncoderPlugin encoder_plugin = {
    .deserialize = encoder_deserialize,
};

static const FlipperAppPluginDescriptor encoder_plugin_descriptor = {
    .appid = ENCODER_STRING(SUBGHZ_ENCODER_PLUGIN_ID),
    .ep_api_version = SUBGHZ_ENCODER_PLUGIN_API_VERSION,
    .entry_point = &encoder_plugin,
};

const FlipperAppPluginDescriptor* subghz_encoder_plugin_ep(void) {
    return &encoder_plugin_descriptor;
}
