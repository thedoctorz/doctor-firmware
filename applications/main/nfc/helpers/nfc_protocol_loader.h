/**
 * @file nfc_protocol_loader.h
 * @brief On-demand loading of protocol implementations from .fal plugins.
 *
 * Protocols that are not compiled into the app (see nfc_protocol_builtins.h)
 * live in their nfc_<protocol>.fal plugin alongside that protocol's UI code.
 * This installs the hook that lib/nfc's protocol registry calls when it is
 * asked for a protocol it does not have yet.
 *
 * Plugins loaded this way stay resident while something holds them (a poller,
 * listener, or the app's protocol-support UI). Unused plugins are reclaimed
 * when a later load runs out of memory, and when the app returns to an idle
 * scene.
 *
 * @see nfc_protocol_registry.h
 */
#pragma once
#include "nfc_api_resolver.h"

#include <nfc/protocols/nfc_protocol.h>
#include "protocol_support/nfc_protocol_build.h"
#include <flipper_application/elf/elf_api_interface.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NfcProtocolLoader NfcProtocolLoader;
typedef struct NfcProtocolSupportPlugin NfcProtocolSupportPlugin;

/**
 * @brief Allocate the loader and install it into the protocol registry.
 *
 * @param[in] api_resolver resolver used for the plugins' imports, and which
 *            each loaded plugin's own published symbols are added to.
 * @returns pointer to the allocated loader instance.
 */
NfcProtocolLoader* nfc_protocol_loader_alloc(NfcApiResolver* api_resolver);

/**
 * @brief Uninstall the loader and free it, along with every plugin it loaded.
 *
 * Must not be called while any poller or listener is still running.
 *
 * @param[in,out] instance pointer to the instance to be deleted.
 */
void nfc_protocol_loader_free(NfcProtocolLoader* instance);

/**
 * @brief Get a protocol's plugin descriptor, loading the plugin if needed.
 *
 * The same plugin carries both the protocol implementation and its UI, so this
 * lets the UI reuse the copy already in memory rather than loading a second one.
 * The returned pointer belongs to the loader and stays valid until it is freed.
 *
 * @param[in] instance pointer to the loader instance.
 * @param[in] protocol identifier of the protocol in question.
 * @returns pointer to the plugin descriptor, or NULL if it could not be loaded.
 */
const NfcProtocolSupportPlugin*
    nfc_protocol_loader_get_plugin(NfcProtocolLoader* instance, NfcProtocol protocol);

/**
 * @brief Map nfc_scan.fal and install its detect-only pollers.
 *
 * Call from the UI thread before the scanner starts. Unused protocol plugins
 * are reclaimed first so a scan only ever holds nfc.fap + the scan pack.
 * @returns false if the pack could not be loaded (then only built-in
 *          protocols can be detected).
 */
/**
 * @brief Whether the given build would have to be loaded to satisfy a request.
 *
 * Only protocols with read/emulate builds ever differ. Unless exact, a request
 * for the read build is satisfied by the full build too.
 */
bool nfc_protocol_loader_build_differs(
    NfcProtocolLoader* instance,
    NfcProtocol protocol,
    NfcProtocolBuild build,
    bool exact);

/**
 * @brief Swap a protocol's plugin for another build of it.
 *
 * No poller/listener may be running and the UI must not hold the plugin. On
 * failure the previous build is restored.
 *
 * @returns true if the requested build is now the one in use.
 */
bool nfc_protocol_loader_set_build(
    NfcProtocolLoader* instance,
    NfcProtocol protocol,
    NfcProtocolBuild build);

bool nfc_protocol_loader_load_scan_pack(NfcProtocolLoader* instance);

/**
 * @brief Remove the detect-only pollers and free nfc_scan.fal.
 *
 * Call from the UI thread after the scanner has been stopped and freed.
 * Safe to call when the pack is not loaded.
 */
void nfc_protocol_loader_unload_scan_pack(NfcProtocolLoader* instance);

#ifdef __cplusplus
}
#endif
