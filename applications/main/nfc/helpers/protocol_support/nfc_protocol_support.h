/**
 * @file nfc_protocol_support.h
 * @brief Interface for application-level protocol support.
 *
 * NFC protocol support helper abstracts common scenes with a single interface
 * and lets each protocol decide on concrete implementation.
 *
 * # Integrating a new protocol into the application
 *
 * Most of the scenes in the NFC application work through abstract APIs, so they do not need
 * protocol-specific versions of themselves. However, when such a situation
 * occurs, the protocol support helper provides another level of abstraction to hide
 * the protocol-specific details and isolate them to separate modules.
 *
 * @see nfc_protocol.h for more information on adding library protocols.
 *
 * The steps for adding support for a library protocol are described below.
 *
 * ## 1. Create the files
 *
 * ### 1.1 Recommended file structure
 *
 * The recommended file structure for a protocol support is as follows:
 *
 * ```text
 * protocol_support
 *        |
 *        +- protocol_name
 *                |
 *                +- protocol_name.h
 *                |
 *                +- protocol_name.c
 *                |
 *                +- protocol_name_render.h
 *                |
 *                +- protocol_name_render.c
 *                |
 * ```
 * ### 1.2 File structure explanation
 *
 * | Filename               | Explanation |
 * |:-----------------------|:------------|
 * | protocol_name.h        | Interface structure declaration. |
 * | protocol_name.c        | Protocol-specific scene implemenatations and definitions. |
 * | protocol_name_render.h | Protocol-specific rendering (formatting) functions. Used for converting protocol data into textual descriptions. |
 * | protocol_name_render.c | Implementations for functions declared in `protocol_name_render.h`.|
 *
 * ## 2. Implement the code
 *
 * ### 2.1 Features
 *
 * Decide what features the protocol will be providing. The features can be combined using bitwise OR (`"|"`).
 * This choice influences which scenes will have to be implemented in step 2.2.
 *
 * @see NfcProtocolFeature for the enumeration of possible features to implement.
 *
 * ### 2.2 Scenes
 *
 * If a particular scene is not implemented, its empty placeholder from nfc_protocol_support_gui_common.h must be used instead.
 *
 * @see nfc_protocol_support_common.h for the enumeration of all scenes that can be implemented.
 * @see nfc_protocol_support_base.h for the scene implementation details.
 *
 * ### 2.3. Registering the protocol support
 *
 * After completing the protocol support, it must be registered within the application in order for it to be usable.
 *
 * In `protocol_name.c`, add `NFC_PROTOCOL_SUPPORT_PLUGIN(protocol_name, NfcProtocolName)` at the bottom,
 * below the `NfcProtocolSupportBase` structure definition.
 *
 * In `application.fam`, add a new entry for the plugin, following the other examples.
 *
 * In nfc_protocol_support.c, add a new entry in the `nfc_protocol_support_plugin_names[]`
 * array under the appropriate index with the name of the plugin (without the `nfc_` prefix).
 *
 * ## Done!
 *
 * @note It will not always be possible to abstract all of the protocol's functionality using the protocol support helper.
 * In such cases, extra scenes are declared on `NfcProtocolSupportBase.extra_scenes` and live in the
 * protocol plugin. The app keeps the `NfcScene` IDs for navigation and dispatches into the plugin
 * (dict attacks, key dictionaries, detect-reader, nested more-info, unlock flows).
 * DES auth key-input/warn stay in the app because Felica and Ultralight share them.
 */
#pragma once

#include "nfc_protocol_build.h"
#include <gui/scene_manager.h>
#include <lib/nfc/protocols/nfc_protocol.h>

#include "nfc_protocol_support_common.h"

typedef struct NfcProtocolSupport NfcProtocolSupport;

void nfc_protocol_support_free(void* context);

/**
 * @brief Load (and pin) the protocol's plugin, running its prepare() helpers.
 *
 * DES auth and other app-side scenes that need protocol helpers call this
 * instead of allocating those helpers in the app.
 */
void nfc_protocol_support_ensure(NfcProtocol protocol, void* context);

/**
 * @brief Make sure the protocol's plugin build can serve the scene being entered.
 *
 * Protocols with read/emulate builds swap to the requested one; unless exact,
 * a request for the read build is also met by the full build. A no-op for
 * other protocols. Must be called with no poller/listener/scanner running and
 * before calling into the protocol's plugin for that scene.
 *
 * @returns true if a suitable build is in use.
 */
bool nfc_protocol_support_require_build(
    NfcProtocol protocol,
    void* context,
    NfcProtocolBuild build,
    bool exact);

/**
 * @brief Load the protocol plugin for an Add Manually generator and fill the device.
 *
 * @param[in,out] instance NFC application.
 * @param[in] generator_type NfcDataGeneratorType value selected in Set Type.
 * @returns true if the plugin loaded and filled @c instance->nfc_device.
 */
bool nfc_protocol_support_generate(void* instance, uint32_t generator_type);

/**
 * @brief Drop the current protocol plugin if no poller or listener is using it.
 *
 * Idle scenes (start, extra actions) call this so going back from a
 * keys/attack screen reclaims the plugin's RAM.
 */
void nfc_protocol_support_release_idle(void* context);

/**
 * @brief Abstract interface for on_enter() scene handler.
 *
 * Is to be called whenever a scene is entered to.
 *
 * @param[in] scene identifier of the scene associated with the handler.
 * @param[in,out] context pointer to a user-specified context (will be passed to concrete handler).
 */
void nfc_protocol_support_on_enter(NfcProtocolSupportScene scene, void* context);

/**
 * @brief Abstract interface for on_event() scene handler.
 *
 * @param[in] scene identifier of the scene associated with the handler.
 * @param[in,out] context pointer to a user-specified context (will be passed to concrete handler).
 * @param[in] event SceneManager event to be handled by the scene.
 * @returns true if the event was consumed, false otherwise.
 */
bool nfc_protocol_support_on_event(
    NfcProtocolSupportScene scene,
    void* context,
    SceneManagerEvent event);

/**
 * @brief Abstract interface for on_exit() scene handler.
 *
 * Is to be called whenever a scene is exited from.
 *
 * @param[in] scene identifier of the scene associated with the handler.
 * @param[in,out] context pointer to a user-specified context (will be passed to concrete handler).
 */
void nfc_protocol_support_on_exit(NfcProtocolSupportScene scene, void* context);

bool nfc_protocol_support_has_feature(
    NfcProtocol protocol,
    void* context,
    NfcProtocolFeature feature);

/**
 * @brief Plugin name for each protocol, as used in plugins/nfc_<name>.fal.
 *
 * Indexed by NfcProtocol.
 */
extern const char* nfc_protocol_support_plugin_names[];
