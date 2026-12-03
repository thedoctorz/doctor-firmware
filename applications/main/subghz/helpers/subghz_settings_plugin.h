#pragma once

#include "subghz_feature_plugin.h"

#define SUBGHZ_SETTINGS_SCENES(X) \
    X(signal_settings)            \
    X(radio_settings)

#define SUBGHZ_SETTINGS_PLUGIN_APP_ID "SubGhzSettingsPlugin"
#define SUBGHZ_SETTINGS_PLUGIN_PATH   SUBGHZ_FEATURE_PLUGIN_DIR "subghz_settings.fal"
