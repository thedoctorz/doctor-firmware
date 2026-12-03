/**
 * @file nfc_protocol_support.c
 * @brief Common implementation of application-level protocol support.
 *
 * @see nfc_protocol_support_base.h
 * @see nfc_protocol_support_common.h
 */
#include "nfc_protocol_support.h"

#include "nfc/nfc_app_i.h"

#include "nfc_protocol_support_base.h"
#include "nfc_protocol_support_extra.h"
#include "nfc_protocol_support_gui_common.h"

#include <nfc/protocols/nfc_protocol_registry.h>


// Under assets/ so the saved-cards browser never lists it.
#define NFC_PROTOCOL_SUPPORT_SWAP_PATH (NFC_APP_FOLDER "/assets/.plugin_swap.nfc")

#define TAG "NfcProtocolSupport"

/**
 * @brief Common scene entry handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
typedef void (*NfcProtocolSupportCommonOnEnter)(NfcApp* instance);

/**
 * @brief Common scene custom event handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 * @param[in] event custom event to be handled.
 * @returns true if the event was handled, false otherwise.
 */
typedef bool (*NfcProtocolSupportCommonOnEvent)(NfcApp* instance, SceneManagerEvent event);

/**
 * @brief Common scene exit handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
typedef void (*NfcProtocolSupportCommonOnExit)(NfcApp* instance);

/**
 * @brief Structure containing common scene handler pointers.
 */
typedef struct {
    NfcProtocolSupportCommonOnEnter on_enter; /**< Pointer to the on_enter() function. */
    NfcProtocolSupportCommonOnEvent on_event; /**< Pointer to the on_event() function. */
    NfcProtocolSupportCommonOnExit on_exit; /**< Pointer to the on_exit() function. */
} NfcProtocolSupportCommonSceneBase;

static const NfcProtocolSupportCommonSceneBase nfc_protocol_support_scenes[];

/**
 * @brief Draw the explanation every scene shows when the protocol's plugin could not be loaded.
 *
 * Without it the app silently behaves as if the card had no features at all, which reads as a
 * broken card rather than as a missing plugin or an out-of-memory condition.
 */
static void nfc_protocol_support_on_enter_load_failed(NfcApp* instance) {
    // Reset first: several common scenes' on_exit clear something other than the widget - the
    // menus clear the submenu, Read the popup, Save Name the text input - so without this the
    // elements pile up across entries.
    widget_reset(instance->widget);
    widget_add_icon_element(instance->widget, 83, 22, &I_WarningDolphinFlip_45x42);
    widget_add_string_element(
        instance->widget, 3, 4, AlignLeft, AlignTop, FontPrimary, "Plugin Not Loaded");
    widget_add_string_multiline_element(
        instance->widget,
        4,
        17,
        AlignLeft,
        AlignTop,
        FontSecondary,
        "Plugin file missing\nor outdated. Update\nthe firmware\nresources.");
    notification_message(instance->notifications, &sequence_error);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
}

static bool nfc_protocol_support_on_event_load_failed(NfcApp* instance, SceneManagerEvent event) {
    UNUSED(instance);
    UNUSED(event);
    // Not consumed: Back falls through to the scene manager and pops the scene.
    return false;
}

#define NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED                 \
    {                                                          \
        .on_enter = nfc_protocol_support_on_enter_load_failed, \
        .on_event = nfc_protocol_support_on_event_load_failed, \
    }

const NfcProtocolSupportBase nfc_protocol_support_empty = {
    .features = NfcProtocolFeatureNone,

    .scene_info = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_more_info = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_read = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_read_menu = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_read_success = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_saved_menu = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_save_name = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_emulate = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
    .scene_write = NFC_PROTOCOL_SUPPORT_SCENE_LOAD_FAILED,
};

/**
 * @brief Did the plugin for this protocol fail to load?
 *
 * The fallback base can only draw the explanation screen. A common scene that sets something up
 * before delegating - a poller, a submenu - has to check first and stop at the explanation:
 * nothing would tear that down afterwards, and drawing the real screen on top of the explanation
 * is exactly the "broken card" impression it exists to avoid.
 */
static bool nfc_protocol_support_failed(const NfcProtocolSupportBase* base) {
    return base == &nfc_protocol_support_empty;
}

struct NfcProtocolSupport {
    NfcProtocol protocol;
    const NfcProtocolSupportBase* base;
    bool acquired;
};

const char* nfc_protocol_support_plugin_names[NfcProtocolNum] = {
    [NfcProtocolIso14443_3a] = "iso14443_3a",
    [NfcProtocolIso14443_3b] = "iso14443_3b",
    [NfcProtocolIso14443_4a] = "iso14443_4a",
    [NfcProtocolIso14443_4b] = "iso14443_4b",
    [NfcProtocolIso15693_3] = "iso15693_3",
    [NfcProtocolFelica] = "felica",
    [NfcProtocolMfUltralight] = "mf_ultralight",
    [NfcProtocolMfClassic] = "mf_classic",
    [NfcProtocolMfPlus] = "mf_plus",
    [NfcProtocolMfDesfire] = "mf_desfire",
    [NfcProtocolSlix] = "slix",
    [NfcProtocolSt25tb] = "st25tb",
    [NfcProtocolNtag4xx] = "ntag4xx",
    [NfcProtocolType4Tag] = "type_4_tag",
    [NfcProtocolEmv] = "emv",
    [NfcProtocolTexkom] = "texkom",
    /* Add new protocol support plugin names here */
};

static void nfc_protocol_support_show_no_memory(NfcApp* instance) {
    DialogMessage* message = dialog_message_alloc();
    dialog_message_set_header(message, "Not enough memory", 64, 2, AlignCenter, AlignTop);
    dialog_message_set_text(
        message,
        "Card support could not\nbe loaded. Exit NFC and\ntry again.",
        64,
        34,
        AlignCenter,
        AlignCenter);
    dialog_message_set_buttons(message, NULL, "OK", NULL);
    dialog_message_show(instance->dialogs, message);
    dialog_message_free(message);
}

void nfc_protocol_support_alloc(NfcProtocol protocol, void* context) {
    furi_assert(context);

    NfcApp* instance = context;

    NfcProtocolSupport* protocol_support = malloc(sizeof(NfcProtocolSupport));
    protocol_support->protocol = protocol;
    protocol_support->base = NULL;

    // The plugin carries both this UI and the protocol implementation, and the
    // loader already keeps one copy of it in memory for the registry. Borrow
    // that instead of loading a second copy of the same file into heap.
    const NfcProtocolSupportPlugin* plugin =
        nfc_protocol_loader_get_plugin(instance->protocol_loader, protocol);

    protocol_support->base = (plugin != NULL) ? plugin->base : NULL;
    protocol_support->acquired = false;
    if(protocol_support->base == NULL) {
        FURI_LOG_E(TAG, "No protocol support for %s", nfc_protocol_get_name(protocol));
        protocol_support->base = &nfc_protocol_support_empty;
        // Without this the screens for the card just come up empty. Nearly
        // always memory (the plugins ship inside nfc.fap), so say that.
        nfc_protocol_support_show_no_memory(instance);
    } else {
        // Pin the plugin so reclaim cannot unload it while UI still holds
        // pointers into its .text. A poller/listener acquire()s separately.
        nfc_protocol_registry_acquire(protocol);
        protocol_support->acquired = true;
        if(protocol_support->base->prepare) {
            protocol_support->base->prepare(instance);
        }
    }

    instance->protocol_support = protocol_support;
}

static void nfc_protocol_support_drop(NfcApp* instance, bool release_helpers) {
    if(instance->protocol_support) {
        if(instance->protocol_support->acquired) {
            // Helpers were allocated by plugin .text; free them before unpin.
            if(release_helpers && instance->protocol_support->base &&
               instance->protocol_support->base->release_helpers) {
                instance->protocol_support->base->release_helpers(instance);
            }
            nfc_protocol_registry_release(instance->protocol_support->protocol);
        }
        free(instance->protocol_support);
        instance->protocol_support = NULL;
    }
}

void nfc_protocol_support_free(void* context) {
    furi_assert(context);
    nfc_protocol_support_drop(context, true);
}

static const NfcProtocolSupportBase*
    nfc_protocol_support_get(NfcProtocol protocol, void* context) {
    furi_assert(context);

    NfcApp* instance = context;

    if(instance->protocol_support && instance->protocol_support->protocol != protocol) {
        nfc_protocol_support_free(instance);
    }
    if(!instance->protocol_support) {
        nfc_protocol_support_alloc(protocol, instance);
    }

    return instance->protocol_support->base;
}

static void nfc_protocol_support_no_loading_popup(void* context, bool show) {
    UNUSED(context);
    UNUSED(show);
}

bool nfc_protocol_support_require_build(
    NfcProtocol protocol,
    void* context,
    NfcProtocolBuild build,
    bool exact) {
    furi_assert(context);
    NfcApp* instance = context;

    // Most transitions keep the build, and with it per-card UI state such as
    // the Ultralight unlock password, so only tear down on a real swap.
    if(!nfc_protocol_loader_build_differs(instance->protocol_loader, protocol, build, exact)) {
        return true;
    }
    if(instance->poller || instance->listener || instance->scanner) {
        FURI_LOG_E(TAG, "Plugin swap with a worker running");
        return false;
    }

    // Every heap block still alive after the old build is unloaded splits the
    // space the new build needs, so the helpers go too (the key cache reloads
    // from its file; the Ultralight password is kept by the app itself).
    nfc_protocol_support_drop(instance, true);

    // The card data was allocated after the old build, so once that build is
    // unloaded the data sits between two free areas, and the larger full build
    // may then fit in neither (57 KB free but a 33 KB largest block, measured).
    // Park the data in a file while swapping so the heap merges into one block.
    NfcDevice* device = instance->nfc_device;
    bool parked = false;
    if(nfc_device_get_protocol(device) == protocol) {
        // No loading popup: this is a scene transition, not a user load.
        nfc_device_set_loading_callback(device, nfc_protocol_support_no_loading_popup, NULL);
        parked = nfc_device_save(device, NFC_PROTOCOL_SUPPORT_SWAP_PATH);
        if(parked) {
            nfc_device_clear(device);
        } else {
            FURI_LOG_W(TAG, "Cannot park card data, swapping in place");
        }
    }

    const bool switched =
        nfc_protocol_loader_set_build(instance->protocol_loader, protocol, build);

    if(parked) {
        // The build in use (new, or the old one restored) reads its own files.
        const bool restored = nfc_device_load(device, NFC_PROTOCOL_SUPPORT_SWAP_PATH);
        storage_simply_remove(instance->storage, NFC_PROTOCOL_SUPPORT_SWAP_PATH);
        furi_check(restored, "NFC card data lost in plugin swap");
    }
    nfc_device_set_loading_callback(device, nfc_show_loading_popup, instance);
    return switched;
}

void nfc_protocol_support_ensure(NfcProtocol protocol, void* context) {
    (void)nfc_protocol_support_get(protocol, context);
}

bool nfc_protocol_support_generate(void* context, uint32_t generator_type) {
    furi_assert(context);
    furi_check(generator_type < NfcDataGeneratorTypeNum);

    NfcApp* instance = context;

    NfcProtocol protocol;
    if(generator_type <= NfcDataGeneratorTypeNTAGI2CPlus2k) {
        protocol = NfcProtocolMfUltralight;
    } else if(generator_type <= NfcDataGeneratorTypeMfClassic4k_7b) {
        protocol = NfcProtocolMfClassic;
    } else if(generator_type <= NfcDataGeneratorTypeMfPlusEV2_4k_7b) {
        protocol = NfcProtocolMfPlus;
    } else {
        protocol = NfcProtocolTexkom;
    }

    nfc_protocol_support_require_build(protocol, instance, NfcProtocolBuildRead, false);
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(base == NULL || base->generate == NULL) {
        FURI_LOG_E(
            TAG,
            "No generator in %s plugin for type %lu",
            nfc_protocol_get_name(protocol),
            (unsigned long)generator_type);
        return false;
    }

    return base->generate(instance, generator_type);
}

/*
 * A scene that needs another build of its protocol's plugin is entered in two
 * steps. Its transition is often started by the plugin being replaced (a menu
 * handler calling scene_manager_next_scene), so unloading that plugin right
 * away would return into freed code. The swap and the scene's own on_enter
 * therefore run on the next event, once every plugin frame has returned.
 */
typedef struct {
    bool pending; /**< Waiting for the swap: the scene's own on_enter has not run. */
    bool failed; /**< The swap did not fit; "Not enough memory" is shown. */
    NfcProtocol protocol;
    NfcProtocolBuild build;
    bool exact;
} NfcProtocolSupportSwap;

static NfcProtocolSupportSwap nfc_protocol_support_swap;

/** @return true if the scene can be entered now, false if it is deferred. */
static bool nfc_protocol_support_begin_scene(
    NfcApp* instance,
    NfcProtocol protocol,
    NfcProtocolBuild build,
    bool exact) {
    nfc_protocol_support_swap.pending = false;
    nfc_protocol_support_swap.failed = false;
    if(protocol >= NfcProtocolNum ||
       !nfc_protocol_loader_build_differs(instance->protocol_loader, protocol, build, exact)) {
        return true;
    }

    nfc_protocol_support_swap.pending = true;
    nfc_protocol_support_swap.protocol = protocol;
    nfc_protocol_support_swap.build = build;
    nfc_protocol_support_swap.exact = exact;

    popup_reset(instance->popup);
    popup_set_header(instance->popup, "Loading", 85, 27, AlignCenter, AlignTop);
    popup_set_icon(instance->popup, 12, 23, &A_Loading_24);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);
    view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventPluginSwap);
    return false;
}

/**
 * @brief Handle an event for a scene whose entry is deferred.
 *
 * @param[out] enter set when the swap is done and the scene's on_enter is due.
 * @return true if the event belonged to the deferred entry.
 */
static bool nfc_protocol_support_swap_on_event(
    NfcApp* instance,
    SceneManagerEvent event,
    bool* enter) {
    *enter = false;
    NfcProtocolSupportSwap* swap = &nfc_protocol_support_swap;
    if(!swap->pending) return false;

    if(event.type == SceneManagerEventTypeCustom && event.event == NfcCustomEventPluginSwap) {
        if(!swap->failed) {
            if(nfc_protocol_support_require_build(
                   swap->protocol, instance, swap->build, swap->exact)) {
                swap->pending = false;
                *enter = true;
            } else {
                swap->failed = true;
                popup_reset(instance->popup);
                popup_set_header(
                    instance->popup, "Not enough memory", 64, 20, AlignCenter, AlignTop);
                popup_set_text(instance->popup, "Press Back", 64, 36, AlignCenter, AlignTop);
            }
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        // on_exit sees the entry still pending and skips the scene's own.
        scene_manager_previous_scene(instance->scene_manager);
    }
    return true;
}

/** @return true if the scene never got entered, so its on_exit must not run. */
static bool nfc_protocol_support_swap_on_exit(NfcApp* instance) {
    if(!nfc_protocol_support_swap.pending) return false;
    nfc_protocol_support_swap.pending = false;
    nfc_protocol_support_swap.failed = false;
    popup_reset(instance->popup);
    return true;
}

static const NfcProtocolSupportExtraScene* nfc_protocol_support_find_extra(
    NfcProtocol protocol,
    uint32_t scene_id,
    NfcApp* instance) {
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(base == NULL || base->extra_scenes == NULL) {
        return NULL;
    }

    for(size_t i = 0; i < base->extra_scene_count; i++) {
        if(base->extra_scenes[i].scene_id == scene_id) {
            return &base->extra_scenes[i];
        }
    }
    return NULL;
}

static bool nfc_protocol_support_extra_needs_dict_attack(uint32_t scene_id) {
    return scene_id == NfcSceneMfClassicDictAttack || scene_id == NfcSceneMfPlusDictAttack ||
           scene_id == NfcSceneMfUltralightCDictAttack ||
           scene_id == NfcSceneMfUltralightAesDictAttack;
}

static void nfc_protocol_support_extra_enter(
    NfcProtocol protocol,
    uint32_t scene_id,
    NfcApp* instance);

void nfc_protocol_support_extra_on_enter(
    NfcProtocol protocol,
    uint32_t scene_id,
    void* context) {
    furi_assert(context);
    NfcApp* instance = context;

    if(nfc_protocol_support_extra_needs_dict_attack(scene_id)) {
        if(!nfc_app_ensure_dict_attack(instance)) {
            FURI_LOG_E(TAG, "DictAttack view alloc failed");
            scene_manager_previous_scene(instance->scene_manager);
            return;
        }
    } else if(scene_id == NfcSceneMfClassicDetectReader) {
        if(!nfc_app_ensure_detect_reader(instance)) {
            FURI_LOG_E(TAG, "DetectReader view alloc failed");
            scene_manager_previous_scene(instance->scene_manager);
            return;
        }
    }

    // Extra scenes live in the build with the radio part they use: the key
    // extraction flow listens to a reader, everything else needs the poller or
    // no radio at all. No screen needs both, so the full build is never loaded.
    const bool listens = scene_id == NfcSceneMfClassicDetectReader ||
                         scene_id == NfcSceneMfClassicMfkeyNoncesInfo ||
                         scene_id == NfcSceneMfClassicMfkeyComplete ||
                         scene_id == NfcSceneMfUltralightCapturePass;
    // MIFARE Classic and Plus keep their radio-less scenes (keys, show keys, more info) in the
    // emulate build too, so their read builds - the biggest plugins - carry only what drives the
    // poller and are never resident under a screen that does not use it.
    bool offline = false;
    if(protocol == NfcProtocolMfPlus) {
        offline = scene_id != NfcSceneMfPlusDictAttack && scene_id != NfcSceneMfPlusUpdateInitial &&
                  scene_id != NfcSceneMfPlusUpdateInitialSuccess &&
                  scene_id != NfcSceneMfPlusUpdateInitialWrongCard;
    } else if(protocol == NfcProtocolMfClassic) {
        offline = scene_id == NfcSceneMfClassicShowKeys || scene_id == NfcSceneMfClassicKeys ||
                  scene_id == NfcSceneMfClassicKeysList ||
                  scene_id == NfcSceneMfClassicKeysDelete ||
                  scene_id == NfcSceneMfClassicKeysAdd ||
                  scene_id == NfcSceneMfClassicKeysWarnDuplicate ||
                  scene_id == NfcSceneMfClassicKeysImport;
    }
    if(nfc_protocol_support_begin_scene(
           instance,
           protocol,
           (listens || offline) ? NfcProtocolBuildEmulate : NfcProtocolBuildRead,
           listens)) {
        nfc_protocol_support_extra_enter(protocol, scene_id, instance);
    }
}

static void nfc_protocol_support_extra_enter(
    NfcProtocol protocol,
    uint32_t scene_id,
    NfcApp* instance) {
    const NfcProtocolSupportExtraScene* extra =
        nfc_protocol_support_find_extra(protocol, scene_id, instance);
    if(extra == NULL || extra->on_enter == NULL) {
        FURI_LOG_E(
            TAG,
            "No extra scene %lu in %s plugin",
            (unsigned long)scene_id,
            nfc_protocol_get_name(protocol));
        scene_manager_previous_scene(instance->scene_manager);
        return;
    }

    extra->on_enter(instance);
}

bool nfc_protocol_support_extra_on_event(
    NfcProtocol protocol,
    uint32_t scene_id,
    void* context,
    SceneManagerEvent event) {
    furi_assert(context);
    NfcApp* instance = context;

    bool enter;
    if(nfc_protocol_support_swap_on_event(instance, event, &enter)) {
        if(enter) nfc_protocol_support_extra_enter(protocol, scene_id, instance);
        return true;
    }

    const NfcProtocolSupportExtraScene* extra =
        nfc_protocol_support_find_extra(protocol, scene_id, instance);
    if(extra == NULL || extra->on_event == NULL) {
        return false;
    }
    return extra->on_event(instance, event);
}

void nfc_protocol_support_extra_on_exit(
    NfcProtocol protocol,
    uint32_t scene_id,
    void* context) {
    furi_assert(context);
    NfcApp* instance = context;

    if(nfc_protocol_support_swap_on_exit(instance)) return;

    // on_enter may have failed to allocate a lazy view and immediately gone
    // back; do not load the plugin or run its on_exit against a NULL view.
    if(nfc_protocol_support_extra_needs_dict_attack(scene_id) && instance->dict_attack == NULL) {
        return;
    }
    if(scene_id == NfcSceneMfClassicDetectReader && instance->detect_reader == NULL) {
        return;
    }

    const NfcProtocolSupportExtraScene* extra =
        nfc_protocol_support_find_extra(protocol, scene_id, instance);
    if(extra != NULL && extra->on_exit != NULL) {
        extra->on_exit(instance);
    }
}

void nfc_protocol_support_release_idle(void* context) {
    furi_assert(context);
    NfcApp* instance = context;

    if(instance->poller != NULL || instance->listener != NULL || instance->scanner != NULL) {
        return;
    }

    if(instance->protocol_support) {
        nfc_protocol_support_free(instance);
    }

    nfc_protocol_registry_reclaim();
    nfc_app_release_idle_resources(instance);
}

// Interface functions
void nfc_protocol_support_on_enter(NfcProtocolSupportScene scene, void* context) {
    furi_assert(scene < NfcProtocolSupportSceneCount);
    furi_assert(context);

    NfcApp* instance = context;
    bool ready = true;
    if(scene == NfcProtocolSupportSceneRead || scene == NfcProtocolSupportSceneWrite) {
        // Only these need the poller. The info, menu and save screens are in
        // every build, so they keep whichever one is resident (no swap when
        // going back from emulation, and the smaller emulate build for saved
        // cards). Reading starts from what the scanner found, not the
        // previous card.
        const NfcProtocol protocol =
            scene == NfcProtocolSupportSceneRead ?
                nfc_detected_protocols_get_selected(instance->detected_protocols) :
                nfc_device_get_protocol(instance->nfc_device);
        ready = nfc_protocol_support_begin_scene(instance, protocol, NfcProtocolBuildRead, true);
    } else if(
        scene == NfcProtocolSupportSceneEmulate || scene == NfcProtocolSupportSceneReadSuccess) {
        // The listener needs the room the read build would take, and so do
        // the larger card parsers run on a fresh read (troika is 15 KB).
        ready = nfc_protocol_support_begin_scene(
            instance,
            nfc_device_get_protocol(instance->nfc_device),
            NfcProtocolBuildEmulate,
            true);
    }
    if(ready) nfc_protocol_support_scenes[scene].on_enter(instance);
}

bool nfc_protocol_support_on_event(
    NfcProtocolSupportScene scene,
    void* context,
    SceneManagerEvent event) {
    furi_assert(scene < NfcProtocolSupportSceneCount);
    furi_assert(context);

    NfcApp* instance = context;
    bool enter;
    if(nfc_protocol_support_swap_on_event(instance, event, &enter)) {
        if(enter) nfc_protocol_support_scenes[scene].on_enter(instance);
        return true;
    }
    return nfc_protocol_support_scenes[scene].on_event(instance, event);
}

void nfc_protocol_support_on_exit(NfcProtocolSupportScene scene, void* context) {
    furi_assert(scene < NfcProtocolSupportSceneCount);
    furi_assert(context);

    NfcApp* instance = context;
    if(nfc_protocol_support_swap_on_exit(instance)) return;
    nfc_protocol_support_scenes[scene].on_exit(instance);
}

bool nfc_protocol_support_has_feature(
    NfcProtocol protocol,
    void* context,
    NfcProtocolFeature feature) {
    furi_assert(context);

    NfcApp* instance = context;
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    const uint32_t features = base->get_features ? base->get_features(instance) : base->features;
    return features & feature;
}

// Common scene handlers
// SceneInfo
static void nfc_protocol_support_scene_info_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    nfc_protocol_support_get(protocol, instance)->scene_info.on_enter(instance);

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureMoreInfo)) {
        widget_add_button_element(
            instance->widget,
            GuiButtonTypeRight,
            "More",
            nfc_protocol_support_common_widget_callback,
            instance);
    }

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
}

static bool nfc_protocol_support_scene_info_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == GuiButtonTypeRight) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneMoreInfo);
            consumed = true;
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        // If the card could not be parsed, return to the respective menu
        if(!scene_manager_get_scene_state(instance->scene_manager, NfcSceneSupportedCard)) {
            const uint32_t scenes[] = {NfcSceneSavedMenu, NfcSceneReadMenu};
            scene_manager_search_and_switch_to_previous_scene_one_of(
                instance->scene_manager, scenes, COUNT_OF(scenes));
            consumed = true;
        }
    }

    return consumed;
}

static void nfc_protocol_support_scene_info_on_exit(NfcApp* instance) {
    widget_reset(instance->widget);
}

// SceneMoreInfo
static void nfc_protocol_support_scene_more_info_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    nfc_protocol_support_get(protocol, instance)->scene_more_info.on_enter(instance);
}

static bool
    nfc_protocol_support_scene_more_info_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    consumed =
        nfc_protocol_support_get(protocol, instance)->scene_more_info.on_event(instance, event);

    return consumed;
}

static void nfc_protocol_support_scene_more_info_on_exit(NfcApp* instance) {
    text_box_reset(instance->text_box);
    widget_reset(instance->widget);
    furi_string_reset(instance->text_box_store);
}

// SceneRead
static void nfc_protocol_support_scene_read_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_detected_protocols_get_selected(instance->detected_protocols);
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);

    if(nfc_protocol_support_failed(base)) {
        // Stop at the explanation screen. Allocating a poller here would leave one that never
        // started, and Back would furi_check inside nfc_poller_stop().
        instance->poller = NULL;
        base->scene_read.on_enter(instance);
        return;
    }

    popup_set_header(instance->popup, "Don't move", 85, 27, AlignCenter, AlignTop);
    popup_set_icon(instance->popup, 12, 23, &A_Loading_24);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);

    if(!nfc_app_alloc_poller(instance, protocol)) {
        scene_manager_previous_scene(instance->scene_manager);
        return;
    }

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);
    //nfc_supported_cards_load_cache(instance->nfc_supported_cards);

    // Start poller with the appropriate callback
    base->scene_read.on_enter(instance);

    nfc_blink_read_start(instance);
}

static bool nfc_protocol_support_scene_read_on_event(NfcApp* instance, SceneManagerEvent event) {
    static const uint32_t previous_scenes[] = {NfcSceneSelectProtocol, NfcSceneStart};
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventPollerSuccess) {
            nfc_app_stop_poller(instance);
            notification_message(instance->notifications, &sequence_success);
            scene_manager_next_scene(instance->scene_manager, NfcSceneReadSuccess);
            dolphin_deed(DolphinDeedNfcReadSuccess);
            consumed = true;
        } else if(event.event == NfcCustomEventPollerIncomplete) {
            nfc_app_stop_poller(instance);
            const NfcProtocol protocol =
                nfc_detected_protocols_get_selected(instance->detected_protocols);
            // Card parsers read through their own synchronous poller (about
            // 13.5 KB), which does not fit next to the read build's scenes for
            // the larger parsers. Only host code is on the stack here, so the
            // swap can be synchronous. If the sync build cannot load, the read
            // build stays and the parsers get whatever memory is left.
            const bool sync_build =
                protocol == NfcProtocolMfClassic &&
                nfc_protocol_support_require_build(
                    protocol, instance, NfcProtocolBuildSync, true);
            bool card_lost;
            const bool card_read = nfc_supported_cards_read(
                instance->nfc_supported_cards, instance->nfc_device, instance->nfc, &card_lost);
            if(card_lost) {
                nfc_device_clear(instance->nfc_device);
                nfc_protocol_support_release_idle(instance);
                scene_manager_search_and_switch_to_previous_scene_one_of(
                    instance->scene_manager, previous_scenes, COUNT_OF(previous_scenes));
                consumed = true;
            } else if(card_read) {
                // ReadSuccess swaps to the emulate build itself.
                notification_message(instance->notifications, &sequence_success);
                scene_manager_next_scene(instance->scene_manager, NfcSceneReadSuccess);
                dolphin_deed(DolphinDeedNfcReadSuccess);
                consumed = true;
            } else if(
                sync_build &&
                !nfc_protocol_support_require_build(
                    protocol, instance, NfcProtocolBuildRead, true)) {
                // The dictionary attack needs the read build back.
                nfc_protocol_support_show_no_memory(instance);
                scene_manager_search_and_switch_to_previous_scene(
                    instance->scene_manager, NfcSceneStart);
                consumed = true;
            } else {
                consumed = nfc_protocol_support_get(protocol, instance)
                               ->scene_read.on_event(instance, event);
            }
        } else if(event.event == NfcCustomEventPollerFailure) {
            nfc_app_stop_poller(instance);
            if(scene_manager_has_previous_scene(instance->scene_manager, NfcSceneDetect)) {
                scene_manager_search_and_switch_to_previous_scene(
                    instance->scene_manager, NfcSceneDetect);
            }
            consumed = true;
        } else if(event.event == NfcCustomEventCardDetected) {
            const NfcProtocol protocol =
                nfc_detected_protocols_get_selected(instance->detected_protocols);
            consumed =
                nfc_protocol_support_get(protocol, instance)->scene_read.on_event(instance, event);
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        nfc_app_stop_poller(instance);
        scene_manager_search_and_switch_to_previous_scene_one_of(
            instance->scene_manager, previous_scenes, COUNT_OF(previous_scenes));
        consumed = true;
    }

    return consumed;
}

static void nfc_protocol_support_scene_read_on_exit(NfcApp* instance) {
    popup_reset(instance->popup);
    // This scene can show the plugin failure screen, which draws into the widget. Leave it
    // behind and the next card's success screen renders on top of "Plugin Not Loaded".
    widget_reset(instance->widget);

    nfc_blink_stop(instance);
}

// SceneReadMenu
static void nfc_protocol_support_scene_read_menu_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(nfc_protocol_support_failed(base)) {
        base->scene_read_menu.on_enter(instance);
        return;
    }

    Submenu* submenu = instance->submenu;

    submenu_add_item(
        submenu,
        "Save",
        SubmenuIndexCommonSave,
        nfc_protocol_support_common_submenu_callback,
        instance);

    if(scene_manager_has_previous_scene(instance->scene_manager, NfcSceneGenerateInfo)) {
        submenu_add_item(
            submenu,
            "Change UID",
            SubmenuIndexCommonEdit,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateUid)) {
        submenu_add_item(
            submenu,
            "Emulate UID",
            SubmenuIndexCommonEmulate,
            nfc_protocol_support_common_submenu_callback,
            instance);

    } else if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateFull)) {
        submenu_add_item(
            submenu,
            "Emulate",
            SubmenuIndexCommonEmulate,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureWrite)) {
        submenu_add_item(
            submenu,
            "Write",
            SubmenuIndexCommonWrite,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    base->scene_read_menu.on_enter(instance);

    submenu_add_item(
        submenu,
        "Info",
        SubmenuIndexCommonInfo,
        nfc_protocol_support_common_submenu_callback,
        instance);

    submenu_set_selected_item(
        instance->submenu,
        scene_manager_get_scene_state(instance->scene_manager, NfcSceneReadMenu));

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewMenu);
}

static bool
    nfc_protocol_support_scene_read_menu_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneReadMenu, event.event);

        if(event.event == SubmenuIndexCommonSave) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSaveName);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonInfo) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneInfo);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonEmulate) {
            dolphin_deed(DolphinDeedNfcEmulate);
            scene_manager_next_scene(instance->scene_manager, NfcSceneEmulate);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonWrite) {
            dolphin_deed(DolphinDeedNfcEmulate);
            scene_manager_next_scene(instance->scene_manager, NfcSceneWrite);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonEdit) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSetUid);
            consumed = true;
        } else {
            const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
            consumed = nfc_protocol_support_get(protocol, instance)
                           ->scene_read_menu.on_event(instance, event);
        }

    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneSavedMenu, 0);
    }

    return consumed;
}

// Same for read_menu and saved_menu
static void nfc_protocol_support_scene_read_saved_menu_on_exit(NfcApp* instance) {
    submenu_reset(instance->submenu);
    // Both menus show the failure screen in place of the submenu; see read_on_exit.
    widget_reset(instance->widget);
}

// SceneReadSuccess
static void nfc_protocol_support_scene_read_success_on_enter(NfcApp* instance) {
    Widget* widget = instance->widget;

    popup_set_header(instance->popup, "Parsing", 85, 27, AlignCenter, AlignTop);
    popup_set_icon(instance->popup, 12, 23, &A_Loading_24);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);

    FuriString* temp_str = furi_string_alloc();
    if(nfc_supported_cards_parse(instance->nfc_supported_cards, instance->nfc_device, temp_str)) {
        widget_add_text_scroll_element(
            instance->widget, 0, 0, 128, 52, furi_string_get_cstr(temp_str));
    } else {
        const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
        nfc_protocol_support_get(protocol, instance)->scene_read_success.on_enter(instance);
    }

    furi_string_free(temp_str);

    widget_add_button_element(
        widget, GuiButtonTypeLeft, "Retry", nfc_protocol_support_common_widget_callback, instance);
    widget_add_button_element(
        widget, GuiButtonTypeRight, "More", nfc_protocol_support_common_widget_callback, instance);

    notification_message_block(instance->notifications, &sequence_set_green_255);
    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
}

static bool
    nfc_protocol_support_scene_read_success_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == GuiButtonTypeLeft) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneRetryConfirm);
            consumed = true;

        } else if(event.event == GuiButtonTypeRight) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneReadMenu);
            consumed = true;
        }

    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_next_scene(instance->scene_manager, NfcSceneExitConfirm);
        consumed = true;
    }

    return consumed;
}

static void nfc_protocol_support_scene_read_success_on_exit(NfcApp* instance) {
    notification_message_block(instance->notifications, &sequence_reset_green);
    // The parse popup keeps its icon after the switch away: the next icon-less popup draws it.
    popup_reset(instance->popup);
    widget_reset(instance->widget);
}

// SceneSavedMenu
static void nfc_protocol_support_scene_saved_menu_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(nfc_protocol_support_failed(base)) {
        base->scene_saved_menu.on_enter(instance);
        return;
    }

    Submenu* submenu = instance->submenu;

    // Header submenu items
    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateUid)) {
        submenu_add_item(
            submenu,
            "Emulate UID",
            SubmenuIndexCommonEmulate,
            nfc_protocol_support_common_submenu_callback,
            instance);

    } else if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateFull)) {
        submenu_add_item(
            submenu,
            "Emulate",
            SubmenuIndexCommonEmulate,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureWrite)) {
        submenu_add_item(
            submenu,
            "Write",
            SubmenuIndexCommonWrite,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEditUid)) {
        submenu_add_item(
            submenu,
            "Edit UID",
            SubmenuIndexCommonEdit,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    // Protocol-dependent menu items
    base->scene_saved_menu.on_enter(instance);

    // Trailer submenu items
    if(nfc_has_shadow_file(instance)) {
        submenu_add_item(
            submenu,
            "Restore to Original State",
            SubmenuIndexCommonRestore,
            nfc_protocol_support_common_submenu_callback,
            instance);
    }

    submenu_add_item(
        submenu,
        "Rename",
        SubmenuIndexCommonRename,
        nfc_protocol_support_common_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "Delete",
        SubmenuIndexCommonDelete,
        nfc_protocol_support_common_submenu_callback,
        instance);
    submenu_add_item(
        submenu,
        "Info",
        SubmenuIndexCommonInfo,
        nfc_protocol_support_common_submenu_callback,
        instance);

    submenu_set_selected_item(
        instance->submenu,
        scene_manager_get_scene_state(instance->scene_manager, NfcSceneSavedMenu));

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewMenu);
}

static bool
    nfc_protocol_support_scene_saved_menu_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneSavedMenu, event.event);

        if(event.event == SubmenuIndexCommonRestore) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneRestoreOriginalConfirm);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonInfo) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSupportedCard);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonRename) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSaveName);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonDelete) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneDelete);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonEmulate) {
            const bool is_added =
                scene_manager_has_previous_scene(instance->scene_manager, NfcSceneSetType);
            dolphin_deed(is_added ? DolphinDeedNfcAddEmulate : DolphinDeedNfcEmulate);
            scene_manager_next_scene(instance->scene_manager, NfcSceneEmulate);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonWrite) {
            const bool is_added =
                scene_manager_has_previous_scene(instance->scene_manager, NfcSceneSetType);
            dolphin_deed(is_added ? DolphinDeedNfcAddEmulate : DolphinDeedNfcEmulate);
            scene_manager_next_scene(instance->scene_manager, NfcSceneWrite);
            consumed = true;
        } else if(event.event == SubmenuIndexCommonEdit) {
            scene_manager_next_scene(instance->scene_manager, NfcSceneSetUid);
            consumed = true;
        } else {
            const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
            consumed = nfc_protocol_support_get(protocol, instance)
                           ->scene_saved_menu.on_event(instance, event);
        }

    } else if(event.type == SceneManagerEventTypeBack) {
        scene_manager_set_scene_state(instance->scene_manager, NfcSceneSavedMenu, 0);
    }

    return consumed;
}

// SceneSaveName

static void nfc_protocol_support_scene_save_name_on_enter(NfcApp* instance) {
    FuriString* folder_path = furi_string_alloc();
    TextInput* text_input = instance->text_input;

    bool name_is_empty = furi_string_empty(instance->file_name);
    if(name_is_empty) {
        furi_string_set(instance->file_path, NFC_APP_FOLDER);
        FuriString* prefix = furi_string_alloc();
        furi_string_set(prefix, nfc_device_get_name(instance->nfc_device, NfcDeviceNameTypeFull));
        furi_string_replace(prefix, "Mifare", "MF");
        furi_string_replace(prefix, " Classic", "C"); // MFC
        furi_string_replace(prefix, "Desfire", "Des"); // MF Des
        furi_string_replace(prefix, "Ultralight", "UL"); // MF UL
        furi_string_replace(prefix, " Plus", "P"); // MFP, NTAG I2CP
        furi_string_replace(prefix, " (Unknown)", "");
        furi_string_replace_all(prefix, " ", "_");
        furi_string_replace_all(prefix, "/", "_");
        name_generator_make_auto(
            instance->text_store, NFC_TEXT_STORE_SIZE, furi_string_get_cstr(prefix));
        furi_string_free(prefix);
        furi_string_set(folder_path, NFC_APP_FOLDER);
    } else {
        nfc_text_store_set(instance, "%s", furi_string_get_cstr(instance->file_name));
        path_extract_dirname(furi_string_get_cstr(instance->file_path), folder_path);
    }

    text_input_set_header_text(text_input, "Name the card");
    text_input_set_result_callback(
        text_input,
        nfc_protocol_support_common_text_input_done_callback,
        instance,
        instance->text_store,
        NFC_NAME_SIZE,
        name_is_empty);

    ValidatorIsFile* validator_is_file = validator_is_file_alloc_init(
        furi_string_get_cstr(folder_path),
        NFC_APP_EXTENSION,
        furi_string_get_cstr(instance->file_name));
    text_input_set_validator(text_input, validator_is_file_callback, validator_is_file);

    furi_string_free(folder_path);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewTextInput);
}

static bool
    nfc_protocol_support_scene_save_name_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventTextInputDone) {
            // Write the replacement before dropping what it replaces: deleting first cost the user
            // both copies whenever the save then failed. Normalise a .shd path (Update from Initial
            // Card leaves one here) so the rename check below cannot read it as a different file
            // and delete what was just written.
            FuriString* replaced_path = furi_string_alloc_set(instance->file_path);
            FuriString* replaced_name = furi_string_alloc_set(instance->file_name);
            if(furi_string_end_with_str(replaced_path, NFC_APP_SHADOW_EXTENSION)) {
                furi_string_replace_at(
                    replaced_path, furi_string_size(replaced_path) - 4, 4, NFC_APP_EXTENSION);
            }
            const bool had_file = !furi_string_empty(instance->file_name);

            furi_string_set(instance->file_name, instance->text_store);

            const bool saved = nfc_save(instance);
            if(saved) {
                // Any shadow beside the new file is stale now, and nfc_load_file() prefers a
                // shadow over the card, so leaving one would silently serve the old data back.
                if(!nfc_delete_shadow_file(instance)) {
                    FURI_LOG_E(TAG, "Failed to remove stale shadow file");
                }
                // Compare the way the filesystem does -- /ext is case-insensitive, so a Card ->
                // card rename lands on the same file and must not be treated as a rename.
                if(had_file && !storage_common_equivalent_path(
                                   instance->storage,
                                   furi_string_get_cstr(replaced_path),
                                   furi_string_get_cstr(instance->file_path))) {
                    if(!nfc_delete_file(instance, replaced_path)) {
                        FURI_LOG_E(TAG, "Failed to remove replaced file");
                    }
                }
            } else {
                // nfc_save() rewrote both on its way to failing; put them back, or the app points
                // at a file that was never written while the original is still on disk.
                furi_string_set(instance->file_path, replaced_path);
                furi_string_set(instance->file_name, replaced_name);
            }
            furi_string_free(replaced_name);
            furi_string_free(replaced_path);

            if(saved) {
                scene_manager_next_scene(instance->scene_manager, NfcSceneSaveSuccess);
                dolphin_deed(
                    scene_manager_has_previous_scene(instance->scene_manager, NfcSceneSetType) ?
                        DolphinDeedNfcAddSave :
                        DolphinDeedNfcSave);

                const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
                consumed = nfc_protocol_support_get(protocol, instance)
                               ->scene_save_name.on_event(instance, event);
            } else {
                consumed = scene_manager_search_and_switch_to_previous_scene(
                    instance->scene_manager, NfcSceneStart);
            }
        }
    }

    return consumed;
}

static void nfc_protocol_support_scene_save_name_on_exit(NfcApp* instance) {
    void* validator_context = text_input_get_validator_callback_context(instance->text_input);
    text_input_set_validator(instance->text_input, NULL, NULL);
    validator_is_file_free(validator_context);

    text_input_reset(instance->text_input);
}

// SceneEmulate
/**
 * @brief Current view displayed on the emulation scene.
 *
 * The emulation scehe has two states: the default one showing information about
 * the card being emulated, and the logs which show the raw data received from the reader.
 *
 * The user has the ability to switch betweeen these two scenes, however the prompt to switch is
 * only shown after some information had appered in the log view.
 */
enum {
    NfcSceneEmulateStateWidget, /**< Widget view is displayed. */
    NfcSceneEmulateStateWidgetLog, /**< Widget view with Log button is displayed */
    NfcSceneEmulateStateTextBox, /**< TextBox view is displayed. */
};

static void nfc_protocol_support_scene_emulate_on_enter(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(nfc_protocol_support_failed(base)) {
        base->scene_emulate.on_enter(instance);
        return;
    }

    Widget* widget = instance->widget;
    TextBox* text_box = instance->text_box;

    FuriString* temp_str = furi_string_alloc();

    widget_add_icon_element(widget, 0, 0, &I_NFC_dolphin_emulation_51x64);

    if(nfc_protocol_support_has_feature(protocol, instance, NfcProtocolFeatureEmulateUid)) {
        widget_add_string_element(
            widget, 90, 26, AlignCenter, AlignCenter, FontPrimary, "Emulating UID");

        size_t uid_len;
        const uint8_t* uid = nfc_device_get_uid(instance->nfc_device, &uid_len);

        for(size_t i = 0; i < uid_len; ++i) {
            furi_string_cat_printf(temp_str, "%02X ", uid[i]);
        }

        furi_string_trim(temp_str);

    } else {
        widget_add_string_element(
            widget, 90, 26, AlignCenter, AlignCenter, FontPrimary, "Emulating");
        if(!furi_string_empty(instance->file_name)) {
            furi_string_printf(
                temp_str,
                "%s\n%s",
                nfc_device_get_name(instance->nfc_device, NfcDeviceNameTypeFull),
                furi_string_get_cstr(instance->file_name));
        } else {
            furi_string_printf(
                temp_str,
                "Unsaved\n%s",
                nfc_device_get_name(instance->nfc_device, NfcDeviceNameTypeFull));
            furi_string_replace_str(temp_str, "Mifare", "MIFARE");
        }
    }

    widget_add_text_box_element(
        widget, 50, 33, 78, 31, AlignCenter, AlignTop, furi_string_get_cstr(temp_str), false);

    furi_string_free(temp_str);

    text_box_set_font(text_box, TextBoxFontHex);
    text_box_set_focus(text_box, TextBoxFocusEnd);
    furi_string_reset(instance->text_box_store);

    // instance->listener is allocated in the respective on_enter() handler
    nfc_protocol_support_get(protocol, instance)->scene_emulate.on_enter(instance);
    if(!instance->listener) {
        scene_manager_previous_scene(instance->scene_manager);
        return;
    }

    scene_manager_set_scene_state(
        instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateWidget);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
    nfc_blink_emulate_start(instance);
}

static bool
    nfc_protocol_support_scene_emulate_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    const uint32_t state = scene_manager_get_scene_state(instance->scene_manager, NfcSceneEmulate);

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventListenerUpdate) {
            // Add data button to widget if data is received for the first time
            if(furi_string_size(instance->text_box_store)) {
                widget_add_button_element(
                    instance->widget,
                    GuiButtonTypeCenter,
                    "Log",
                    nfc_protocol_support_common_widget_callback,
                    instance);
                scene_manager_set_scene_state(
                    instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateWidgetLog);
            }
            // Update TextBox data
            text_box_set_text(instance->text_box, furi_string_get_cstr(instance->text_box_store));
            consumed = true;
        } else if(event.event == GuiButtonTypeCenter) {
            if(state == NfcSceneEmulateStateWidgetLog) {
                view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewTextBox);
                scene_manager_set_scene_state(
                    instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateTextBox);
                consumed = true;
            }
        }
    } else if(event.type == SceneManagerEventTypeBack) {
        if(state == NfcSceneEmulateStateTextBox) {
            view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewWidget);
            scene_manager_set_scene_state(
                instance->scene_manager, NfcSceneEmulate, NfcSceneEmulateStateWidgetLog);
            consumed = true;
        }
    }

    return consumed;
}

static void nfc_protocol_support_scene_emulate_stop_listener(NfcApp* instance) {
    if(!instance->listener) {
        return;
    }

    nfc_listener_stop(instance->listener);

    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    if(protocol == nfc_listener_get_protocol(instance->listener)) {
        const NfcDeviceData* data = nfc_listener_get_data(instance->listener, protocol);

        if(!nfc_device_is_equal_data(instance->nfc_device, protocol, data)) {
            nfc_device_set_data(instance->nfc_device, protocol, data);
            nfc_save_shadow_file(instance);
        }
    }

    nfc_listener_free(instance->listener);
    instance->listener = NULL;
}

static void nfc_protocol_support_scene_emulate_on_exit(NfcApp* instance) {
    nfc_protocol_support_scene_emulate_stop_listener(instance);

    // Clear view
    widget_reset(instance->widget);
    text_box_reset(instance->text_box);
    furi_string_reset(instance->text_box_store);

    nfc_blink_stop(instance);
}

// SceneWrite
/**
 * @brief Current view displayed on the write scene.
 *
 * The emulation scene has five states, some protocols may not use all states.
 * Protocol handles poller events, when scene state needs to change it should
 * fill text_box_store with a short caption (when applicable) before sending
 * the relevant view dispatcher event.
 */
enum {
    NfcSceneWriteStateSearching, /**< Ask user to touch the card. Event: on_enter, CardLost. Needs caption. */
    NfcSceneWriteStateWriting, /**< Ask not to move while writing. Event: CardDetected. No caption. */
    NfcSceneWriteStateSuccess, /**< Card written successfully. Event: PollerSuccess. No caption. */
    NfcSceneWriteStateFailure, /**< An error is displayed. Event: PollerFailure. Needs caption. */
    NfcSceneWriteStateWrongCard, /**< Wrong card was presented. Event: WrongCard. Needs caption. */
};

static void nfc_protocol_support_scene_write_popup_callback(void* context) {
    NfcApp* instance = context;
    view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventViewExit);
}

void nfc_protocol_support_scene_write_widget_callback(
    GuiButtonType result,
    InputType type,
    void* context) {
    NfcApp* instance = context;
    if(type == InputTypeShort && result == GuiButtonTypeLeft) {
        view_dispatcher_send_custom_event(instance->view_dispatcher, NfcCustomEventRetry);
    }
}

static void nfc_protocol_support_scene_write_setup_view(NfcApp* instance) {
    Popup* popup = instance->popup;
    Widget* widget = instance->widget;
    popup_reset(popup);
    widget_reset(widget);
    uint32_t state = scene_manager_get_scene_state(instance->scene_manager, NfcSceneWrite);
    NfcView view = NfcViewPopup;

    if(state == NfcSceneWriteStateSearching) {
        popup_set_header(popup, "Writing", 95, 20, AlignCenter, AlignCenter);
        popup_set_text(
            popup,
            furi_string_get_cstr(instance->text_box_store),
            95,
            38,
            AlignCenter,
            AlignCenter);
        popup_set_icon(popup, 0, 8, &I_NFC_manual_60x50);
    } else if(state == NfcSceneWriteStateWriting) {
        popup_set_header(popup, "Writing\nDon't move...", 52, 32, AlignLeft, AlignCenter);
        popup_set_icon(popup, 12, 23, &A_Loading_24);
    } else if(state == NfcSceneWriteStateSuccess) {
        popup_set_header(popup, "Successfully\nwritten!", 126, 2, AlignRight, AlignTop);
        popup_set_icon(popup, 0, 9, &I_DolphinSuccess_91x55);
        popup_set_timeout(popup, 1500);
        popup_set_context(popup, instance);
        popup_set_callback(popup, nfc_protocol_support_scene_write_popup_callback);
        popup_enable_timeout(popup);
    } else if(state == NfcSceneWriteStateFailure) {
        view = NfcViewWidget;
        widget_add_string_element(
            widget, 7, 4, AlignLeft, AlignTop, FontPrimary, "Writing gone wrong!");
        widget_add_string_multiline_element(
            widget,
            7,
            17,
            AlignLeft,
            AlignTop,
            FontSecondary,
            furi_string_get_cstr(instance->text_box_store));
        widget_add_icon_element(widget, 83, 22, &I_WarningDolphinFlip_45x42);
        widget_add_button_element(
            widget,
            GuiButtonTypeLeft,
            "Retry",
            nfc_protocol_support_scene_write_widget_callback,
            instance);
    } else if(state == NfcSceneWriteStateWrongCard) {
        view = NfcViewWidget;
        widget_add_string_element(widget, 3, 4, AlignLeft, AlignTop, FontPrimary, "Wrong card!");
        widget_add_string_multiline_element(
            widget,
            4,
            17,
            AlignLeft,
            AlignTop,
            FontSecondary,
            furi_string_get_cstr(instance->text_box_store));
        widget_add_icon_element(widget, 83, 22, &I_WarningDolphinFlip_45x42);
        widget_add_button_element(
            widget,
            GuiButtonTypeLeft,
            "Retry",
            nfc_protocol_support_scene_write_widget_callback,
            instance);
    }

    view_dispatcher_switch_to_view(instance->view_dispatcher, view);
}

static void nfc_protocol_support_scene_write_on_enter(NfcApp* instance) {
    scene_manager_set_scene_state(
        instance->scene_manager, NfcSceneWrite, NfcSceneWriteStateSearching);
    furi_string_reset(instance->text_box_store);

    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);

    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);
    if(nfc_protocol_support_failed(base)) {
        // Stop at the explanation screen - setup_view() would reset the widget it draws into
        // and start the emulation LED for a write that cannot happen.
        instance->poller = NULL;
        base->scene_write.on_enter(instance);
        return;
    }

    // instance->poller is allocated in the respective on_enter() handler
    nfc_protocol_support_get(protocol, instance)->scene_write.on_enter(instance);
    if(!instance->poller) {
        scene_manager_previous_scene(instance->scene_manager);
        return;
    }

    nfc_protocol_support_scene_write_setup_view(instance);
    nfc_blink_emulate_start(instance);
}

static bool nfc_protocol_support_scene_write_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        uint32_t new_state = -1;
        bool stop_poller = false;

        if(event.event == NfcCustomEventCardDetected) {
            new_state = NfcSceneWriteStateWriting;
            consumed = true;
        } else if(event.event == NfcCustomEventCardLost) {
            new_state = NfcSceneWriteStateSearching;
            consumed = true;
        } else if(event.event == NfcCustomEventPollerSuccess) {
            dolphin_deed(DolphinDeedNfcSave);
            notification_message(instance->notifications, &sequence_success);
            new_state = NfcSceneWriteStateSuccess;
            stop_poller = true;
            consumed = true;
        } else if(event.event == NfcCustomEventPollerFailure) {
            notification_message(instance->notifications, &sequence_error);
            new_state = NfcSceneWriteStateFailure;
            stop_poller = true;
            consumed = true;
        } else if(event.event == NfcCustomEventWrongCard) {
            notification_message(instance->notifications, &sequence_error);
            new_state = NfcSceneWriteStateWrongCard;
            stop_poller = true;
            consumed = true;
        } else if(event.event == NfcCustomEventViewExit) {
            scene_manager_previous_scene(instance->scene_manager);
            consumed = true;
        } else if(event.event == NfcCustomEventRetry) {
            nfc_protocol_support_scenes[NfcProtocolSupportSceneWrite].on_exit(instance);
            nfc_protocol_support_scenes[NfcProtocolSupportSceneWrite].on_enter(instance);
            consumed = true;
        }

        if(stop_poller) {
            nfc_app_stop_poller(instance);
            nfc_blink_stop(instance);
        }
        if(new_state != (uint32_t)-1) {
            scene_manager_set_scene_state(instance->scene_manager, NfcSceneWrite, new_state);
            nfc_protocol_support_scene_write_setup_view(instance);
        }
    }

    return consumed;
}

static void nfc_protocol_support_scene_write_on_exit(NfcApp* instance) {
    nfc_app_stop_poller(instance);

    // Clear view
    popup_reset(instance->popup);
    widget_reset(instance->widget);
    furi_string_reset(instance->text_box_store);

    nfc_blink_stop(instance);
}

static void nfc_protocol_support_scene_rpc_on_enter(NfcApp* instance) {
    UNUSED(instance);
}

static bool nfc_protocol_support_scene_rpc_setup_ui_and_emulate(NfcApp* instance) {
    const NfcProtocol protocol = nfc_device_get_protocol(instance->nfc_device);
    // Swap first: a base fetched before the swap points into the build it unloads.
    nfc_protocol_support_require_build(protocol, instance, NfcProtocolBuildEmulate, true);
    const NfcProtocolSupportBase* base = nfc_protocol_support_get(protocol, instance);

    if(nfc_protocol_support_failed(base)) {
        // No listener gets allocated, so reporting success would leave the caller believing the
        // card is emulating, and nfc_listener_stop() would take a NULL on session close.
        base->scene_emulate.on_enter(instance);
        return false;
    }

    nfc_text_store_set(instance, "emulating\n%s", furi_string_get_cstr(instance->file_name));

    popup_set_header(instance->popup, "NFC", 89, 42, AlignCenter, AlignBottom);
    popup_set_text(instance->popup, instance->text_store, 89, 44, AlignCenter, AlignTop);
    popup_set_icon(instance->popup, 0, 12, &I_RFIDDolphinSend_97x61);

    view_dispatcher_switch_to_view(instance->view_dispatcher, NfcViewPopup);

    notification_message(instance->notifications, &sequence_display_backlight_on);
    nfc_blink_emulate_start(instance);

    base->scene_emulate.on_enter(instance);

    instance->rpc_state = NfcRpcStateEmulating;
    return true;
}

static bool nfc_protocol_support_scene_rpc_on_event(NfcApp* instance, SceneManagerEvent event) {
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        if(event.event == NfcCustomEventRpcLoadFile) {
            bool success = false;
            if(instance->rpc_state == NfcRpcStateIdle) {
                if(nfc_load_file(instance, instance->file_path, false)) {
                    success = nfc_protocol_support_scene_rpc_setup_ui_and_emulate(instance);
                    if(!success) {
                        rpc_system_app_set_error_code(
                            instance->rpc_ctx, RpcAppSystemErrorCodeInternalParse);
                        rpc_system_app_set_error_text(
                            instance->rpc_ctx, "Cannot load protocol plugin");
                    }
                } else {
                    rpc_system_app_set_error_code(
                        instance->rpc_ctx, RpcAppSystemErrorCodeParseFile);
                    rpc_system_app_set_error_text(instance->rpc_ctx, "Cannot load key file");
                }
            }
            rpc_system_app_confirm(instance->rpc_ctx, success);
        } else if(event.event == NfcCustomEventRpcExit) {
            rpc_system_app_confirm(instance->rpc_ctx, true);
            scene_manager_stop(instance->scene_manager);
            view_dispatcher_stop(instance->view_dispatcher);
        } else if(event.event == NfcCustomEventRpcSessionClose) {
            scene_manager_stop(instance->scene_manager);
            view_dispatcher_stop(instance->view_dispatcher);
        }
        consumed = true;
    }

    return consumed;
}

static void nfc_protocol_support_scene_rpc_on_exit(NfcApp* instance) {
    if(instance->rpc_state == NfcRpcStateEmulating) {
        nfc_protocol_support_scene_emulate_stop_listener(instance);
    }

    popup_reset(instance->popup);
    text_box_reset(instance->text_box);
    furi_string_reset(instance->text_box_store);

    nfc_blink_stop(instance);
}

static const NfcProtocolSupportCommonSceneBase
    nfc_protocol_support_scenes[NfcProtocolSupportSceneCount] = {
        [NfcProtocolSupportSceneInfo] =
            {
                .on_enter = nfc_protocol_support_scene_info_on_enter,
                .on_event = nfc_protocol_support_scene_info_on_event,
                .on_exit = nfc_protocol_support_scene_info_on_exit,
            },
        [NfcProtocolSupportSceneMoreInfo] =
            {
                .on_enter = nfc_protocol_support_scene_more_info_on_enter,
                .on_event = nfc_protocol_support_scene_more_info_on_event,
                .on_exit = nfc_protocol_support_scene_more_info_on_exit,
            },
        [NfcProtocolSupportSceneRead] =
            {
                .on_enter = nfc_protocol_support_scene_read_on_enter,
                .on_event = nfc_protocol_support_scene_read_on_event,
                .on_exit = nfc_protocol_support_scene_read_on_exit,
            },
        [NfcProtocolSupportSceneReadMenu] =
            {
                .on_enter = nfc_protocol_support_scene_read_menu_on_enter,
                .on_event = nfc_protocol_support_scene_read_menu_on_event,
                .on_exit = nfc_protocol_support_scene_read_saved_menu_on_exit,
            },
        [NfcProtocolSupportSceneReadSuccess] =
            {
                .on_enter = nfc_protocol_support_scene_read_success_on_enter,
                .on_event = nfc_protocol_support_scene_read_success_on_event,
                .on_exit = nfc_protocol_support_scene_read_success_on_exit,
            },
        [NfcProtocolSupportSceneSavedMenu] =
            {
                .on_enter = nfc_protocol_support_scene_saved_menu_on_enter,
                .on_event = nfc_protocol_support_scene_saved_menu_on_event,
                .on_exit = nfc_protocol_support_scene_read_saved_menu_on_exit,
            },
        [NfcProtocolSupportSceneSaveName] =
            {
                .on_enter = nfc_protocol_support_scene_save_name_on_enter,
                .on_event = nfc_protocol_support_scene_save_name_on_event,
                .on_exit = nfc_protocol_support_scene_save_name_on_exit,
            },
        [NfcProtocolSupportSceneEmulate] =
            {
                .on_enter = nfc_protocol_support_scene_emulate_on_enter,
                .on_event = nfc_protocol_support_scene_emulate_on_event,
                .on_exit = nfc_protocol_support_scene_emulate_on_exit,
            },
        [NfcProtocolSupportSceneWrite] =
            {
                .on_enter = nfc_protocol_support_scene_write_on_enter,
                .on_event = nfc_protocol_support_scene_write_on_event,
                .on_exit = nfc_protocol_support_scene_write_on_exit,
            },
        [NfcProtocolSupportSceneRpc] =
            {
                .on_enter = nfc_protocol_support_scene_rpc_on_enter,
                .on_event = nfc_protocol_support_scene_rpc_on_event,
                .on_exit = nfc_protocol_support_scene_rpc_on_exit,
            },
};
