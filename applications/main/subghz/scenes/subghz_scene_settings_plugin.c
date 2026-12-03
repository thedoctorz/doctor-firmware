#include "../subghz_i.h" // IWYU pragma: keep
#include "../helpers/subghz_settings_plugin.h"

static const SubGhzScenePluginInfo subghz_settings_plugin_info = {
    .app_id = SUBGHZ_SETTINGS_PLUGIN_APP_ID,
    .path = SUBGHZ_SETTINGS_PLUGIN_PATH,
    .missing_message = "Settings plugin\nis missing or\noutdated. Update\nresources.",
};

#define SUBGHZ_SCENE_PLUGIN_SLOT(subghz) ((subghz)->settings_plugin)
#define SUBGHZ_SCENE_PLUGIN_INFO         subghz_settings_plugin_info

SUBGHZ_SCENE_PLUGIN_STUBS(SUBGHZ_SETTINGS_SCENES)
