/**
 * @file nfc_protocol_support_base.h
 * @brief Abstract interface for application-level protocol support.
 */
#pragma once

#include <stddef.h>
#include <core/string.h>

#include "../../nfc_app.h"
#include "../../nfc_app_i.h"

#include <lib/flipper_application/flipper_application.h>
#include <flipper_application/elf/elf_api_interface.h>
#include <nfc/protocols/nfc_protocol_registry.h>

/**
 * @brief Scene entry handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 */
typedef void (*NfcProtocolSupportOnEnter)(NfcApp* instance);

/**
 * @brief Scene event handler.
 *
 * @param[in,out] instance pointer to the NFC application instance.
 * @param[in] event scene manager event that has occurred.
 * @returns true if the event was handled, false otherwise.
 */
typedef bool (*NfcProtocolSupportOnEvent)(NfcApp* instance, SceneManagerEvent event);

/**
 * @brief Abstract scene interface.
 *
 * on_exit() handler is not implemented due to being redundant.
 */
typedef struct {
    NfcProtocolSupportOnEnter on_enter; /**< Pointer to the on_enter() function. */
    NfcProtocolSupportOnEvent on_event; /**< Pointer to the on_event() function. */
} NfcProtocolSupportSceneBase;

/**
 * @brief Extra (protocol-private) scene handlers.
 *
 * Unlike the generic scenes, extra scenes own their on_exit() cleanup.
 * Signatures match the scene manager so existing scene files can be
 * moved into the plugin without rewriting every handler.
 */
typedef struct {
    uint32_t scene_id; /**< NfcScene identifier this slot implements. */
    void (*on_enter)(void* context);
    bool (*on_event)(void* context, SceneManagerEvent event);
    void (*on_exit)(void* context);
} NfcProtocolSupportExtraScene;

/**
 * @brief Abstract protocol support interface.
 */
typedef struct {
    const uint32_t features; /**< Feature bitmask supported by the protocol. */

    /**
     * @brief Optional per-card feature bitmask.
     *
     * When non-NULL, this overrides @c features and is evaluated against the currently loaded card,
     * letting a protocol vary its feature set by card type (e.g. an identity-only variant that
     * emulates UID only and has no memory dump). Receives the app instance for card-data access.
     */
    uint32_t (*get_features)(NfcApp* instance);

    /**
     * @brief Handlers for protocol-specific info scene.
     *
     * This scene displays general information about a saved or recently read card.
     * It may include a button that will lead to more information being shown.
     */
    NfcProtocolSupportSceneBase scene_info;

    /**
     * @brief Handlers for protocol-specific extended info scene.
     *
     * This scene shows more information about a saved or
     * recently read card, such as memory dumps.
     *
     * It may include (a) button(s) and/or menu(s) that will lead to
     * protocol-specific scenes not covered in this helper.
     */
    NfcProtocolSupportSceneBase scene_more_info;

    /**
     * @brief Handlers for protocol-specific read scene.
     *
     * This scene is activated when a read operation is in progress.
     * It is responsible for creating a poller and for handling its events.
     */
    NfcProtocolSupportSceneBase scene_read;

    /**
     * @brief Handlers for protocol-specific read menu scene.
     *
     * This scene presents the user with options available for the
     * recenly read card. Such options may include:
     * * Saving
     * * Getting information
     * * Emulating etc.
     */
    NfcProtocolSupportSceneBase scene_read_menu;

    /**
     * @brief Handlers for protocol-specific read success scene.
     *
     * This scene is activated after a successful read operation.
     * It is responsible for displaying a very short summary about
     * the card that was just read.
     */
    NfcProtocolSupportSceneBase scene_read_success;

    /**
     * @brief Handlers for protocol-specific saved file menu scene.
     *
     * This scene presents the user with options available for a
     * card loaded from file. Such options may include:
     * * Renaming
     * * Deleting
     * * Getting information
     * * Emulating etc.
     */
    NfcProtocolSupportSceneBase scene_saved_menu;

    /**
     * @brief Handlers for protocol-specific name entry scene.
     *
     * This scene is used to enter a file name when saving or renaming a file.
     */
    NfcProtocolSupportSceneBase scene_save_name;

    /**
     * @brief Handlers for protocol-specific emulate scene.
     *
     * This scene is activated when an emulation operation is in progress.
     * It is responsible for creating a listener and for handling its events.
     */
    NfcProtocolSupportSceneBase scene_emulate;

    /**
     * @brief Handlers for protocol-specific write scene.
     *
     * This scene is activated when a write operation is in progress.
     * It is responsible for creating a poller, handling its events and
     * displaying short captions for what is happening.
     */
    NfcProtocolSupportSceneBase scene_write;

    /**
     * @brief Protocol-specific extra scenes that do not fit the generic set.
     *
     * Dict attacks, key management, detect-reader, nested more-info, unlock
     * flows, etc. live here so they are loaded with the protocol plugin
     * instead of occupying the app's .text for every card type. NULL / 0
     * when the protocol has no extra scenes.
     *
     * Scene IDs are NfcScene values. The app keeps those IDs for navigation
     * and dispatches into this table when the matching stub scene is entered.
     */
    const NfcProtocolSupportExtraScene* extra_scenes;
    size_t extra_scene_count;

    /**
     * @brief Allocate protocol-private helpers on the app instance.
     *
     * Key caches, auth contexts, unlock state, etc. live in the plugin so the
     * app does not pay for them in .text. Called when the plugin is pinned.
     * NULL when the protocol has no helpers.
     */
    void (*prepare)(NfcApp* instance);

    /**
     * @brief Free protocol-private helpers before the plugin is unpinned.
     *
     * Must run while the plugin is still loaded: the free functions live in it.
     * NULL when the protocol has no helpers.
     */
    void (*release_helpers)(NfcApp* instance);

    /**
     * @brief Fill a blank card of this protocol (Add Manually).
     *
     * Lives in the plugin so generating a Classic/Plus/Ultralight card does not
     * link those implementations into the FAP. @c generator_type is an
     * NfcDataGeneratorType value for this protocol. NULL when the protocol
     * cannot be added manually.
     *
     * @returns true if the device was filled.
     */
    bool (*generate)(NfcApp* instance, uint32_t generator_type);
} NfcProtocolSupportBase;

/**
 * @brief Unique string identifier for protocol support plugins.
 */
#define NFC_PROTOCOL_SUPPORT_PLUGIN_APP_ID "NfcProtocolSupportPlugin"

/**
 * @brief Currently supported plugin API version.
 */
#define NFC_PROTOCOL_SUPPORT_PLUGIN_API_VERSION 6

/**
 * @brief Protocol support plugin interface.
 */
typedef struct NfcProtocolSupportPlugin {
    NfcProtocol protocol; /**< Identifier of the protocol this plugin implements. */
    const NfcProtocolSupportBase* base; /**< Pointer to the protocol support interface. */
    /**
     * @brief Pointer to the protocol's lib/nfc implementation, or NULL.
     *
     * Set when the plugin also carries the protocol's device/poller/listener
     * implementation instead of it being compiled into the app. The app
     * registers this with nfc_protocol_registry on load.
     *
     * @see nfc_protocol_registry.h, nfc_protocol_builtins.h
     */
    const NfcProtocolVtable* vtable;
    /**
     * @brief Symbols this plugin publishes for other plugins, or NULL.
     *
     * Card parsers call into the protocol they are parsing. Exporting those
     * symbols from the app instead would link the protocol's implementation
     * into the app, which is exactly what moving it into a plugin avoids, so
     * the plugin publishes them itself. The app adds this to its composite
     * resolver while the plugin is loaded.
     */
    const ElfApiInterface* (*api)(void);
    /**
     * @brief Which build of the protocol's plugin this is (NfcProtocolBuild).
     *
     * The largest protocols ship three builds of the same sources, and the app
     * keeps only the one the current screen needs resident:
     * - Full (nfc_<name>.fal): everything, for the rarely used extra scenes.
     * - Read (nfc_<name>_read.fal): no listener and only the extra scenes on
     *   the read path, so reading and dictionary attacks leave room to work.
     * - Emulate (nfc_<name>_emu.fal): device and listener only.
     * Every other protocol has only the full build.
     */
    uint8_t build;
} NfcProtocolSupportPlugin;

/** A generic scene slot that does nothing (used by emulate-only builds). */
#define NFC_PROTOCOL_SUPPORT_SCENE_EMPTY                        \
    {                                                           \
        .on_enter = nfc_protocol_support_common_on_enter_empty, \
        .on_event = nfc_protocol_support_common_on_event_empty, \
    }

#include "nfc_protocol_build.h"

#if defined(NFC_PROTOCOL_SUPPORT_EMULATE_ONLY)
#define NFC_PROTOCOL_SUPPORT_PLUGIN_BUILD NfcProtocolBuildEmulate
#elif defined(NFC_PROTOCOL_SUPPORT_READ_ONLY)
#define NFC_PROTOCOL_SUPPORT_PLUGIN_BUILD NfcProtocolBuildRead
#elif defined(NFC_PROTOCOL_SUPPORT_SYNC_ONLY)
#define NFC_PROTOCOL_SUPPORT_PLUGIN_BUILD NfcProtocolBuildSync
#else
#define NFC_PROTOCOL_SUPPORT_PLUGIN_BUILD NfcProtocolBuildFull
#endif

/**
 * @brief Declare a protocol support plugin that only provides the app-side UI.
 *
 * The protocol's lib/nfc implementation is expected to be compiled into the app.
 */
#define NFC_PROTOCOL_SUPPORT_PLUGIN(name, protocol) \
    NFC_PROTOCOL_SUPPORT_PLUGIN_EX(name, protocol, NULL)

/**
 * @brief Declare a protocol support plugin that also provides the protocol itself.
 *
 * @param name plugin name, as used in the entry point and descriptor symbols.
 * @param protocol identifier of the protocol this plugin implements.
 * @param protocol_vtable pointer to an NfcProtocolVtable, or NULL for none.
 */
#define NFC_PROTOCOL_SUPPORT_PLUGIN_EX(name, protocol, protocol_vtable) \
    NFC_PROTOCOL_SUPPORT_PLUGIN_API(name, protocol, protocol_vtable, NULL)

/**
 * @brief Declare a protocol support plugin that also publishes its own symbols.
 *
 * @param name plugin name, as used in the entry point and descriptor symbols.
 * @param protocol identifier of the protocol this plugin implements.
 * @param protocol_vtable pointer to an NfcProtocolVtable, or NULL for none.
 * @param plugin_api function returning an ElfApiInterface*, or NULL for none.
 */
#define NFC_PROTOCOL_SUPPORT_PLUGIN_API(name, protocol, protocol_vtable, plugin_api) \
    static const NfcProtocolSupportPlugin nfc_protocol_support_##name##_desc = {     \
        protocol,                                                                    \
        &nfc_protocol_support_##name,                                                \
        protocol_vtable,                                                             \
        plugin_api,                                                                  \
        NFC_PROTOCOL_SUPPORT_PLUGIN_BUILD,                                           \
    };                                                                               \
                                                                                     \
    static const FlipperAppPluginDescriptor plugin_descriptor_##name = {             \
        .appid = NFC_PROTOCOL_SUPPORT_PLUGIN_APP_ID,                                 \
        .ep_api_version = NFC_PROTOCOL_SUPPORT_PLUGIN_API_VERSION,                   \
        .entry_point = &nfc_protocol_support_##name##_desc,                          \
    };                                                                               \
                                                                                     \
    const FlipperAppPluginDescriptor* nfc_##name##_ep(void) {                        \
        return &plugin_descriptor_##name;                                            \
    }
