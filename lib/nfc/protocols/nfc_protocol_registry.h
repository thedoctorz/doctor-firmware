/**
 * @file nfc_protocol_registry.h
 * @brief Runtime registry of protocol implementations.
 *
 * Protocol implementations used to be reachable through three static arrays
 * (nfc_devices, nfc_pollers_api, nfc_listeners_api). Because every element of
 * those arrays named a protocol's vtable, touching any one of them linked all
 * protocols into the binary. That is affordable when lib/nfc lives in firmware
 * flash, but not when it is compiled into a .fap: the whole of lib/nfc is then
 * resident in heap for as long as the app runs.
 *
 * This registry replaces those arrays with a lookup that can be filled in at
 * runtime. Protocols that stay compiled into the app register themselves at
 * startup; the rest are supplied by their .fal plugin, which is loaded on first
 * use through the loader callback installed by the host application.
 *
 * @see nfc_protocol.h for the protocol tree.
 */
#pragma once

#include "nfc_protocol.h"
#include "nfc_device_base_i.h"
#include "nfc_poller_base.h"
#include "nfc_listener_base.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief The three implementation interfaces belonging to one protocol.
 *
 * Only the device interface is mandatory. A protocol that cannot be polled or
 * emulated leaves the corresponding pointer NULL, exactly as the old arrays did.
 */
typedef struct {
    const NfcDeviceBase* device; /**< Device interface. Must not be NULL. */
    const NfcPollerBase* poller; /**< Poller interface, or NULL if unsupported. */
    const NfcListenerBase* listener; /**< Listener interface, or NULL if unsupported. */
} NfcProtocolVtable;

/**
 * @brief Callback asked to make a protocol's implementation available.
 *
 * Invoked at most once per protocol per miss. The implementation is expected to
 * call nfc_protocol_registry_register() before returning true. Returning false
 * means the protocol is unavailable; the registry will retry on the next lookup.
 *
 * @param[in] protocol identifier of the protocol to load.
 * @param[in] context user context passed to nfc_protocol_registry_set_loader().
 * @returns true if the protocol was registered, false otherwise.
 */
typedef bool (*NfcProtocolRegistryLoader)(NfcProtocol protocol, void* context);

/**
 * @brief Callback asked to unload a protocol previously supplied by the loader.
 *
 * @param[in] protocol identifier of the protocol to unload.
 * @param[in] context user context passed to nfc_protocol_registry_set_loader().
 */
typedef void (*NfcProtocolRegistryUnloader)(NfcProtocol protocol, void* context);

/**
 * @brief Install the on-demand loader.
 *
 * Without a loader the registry only resolves protocols that registered
 * themselves, which is the correct behaviour for callers that do not have a
 * plugin system available.
 *
 * @param[in] loader callback to invoke on a lookup miss, or NULL to remove it.
 * @param[in] context user context to pass to the callback.
 */
void nfc_protocol_registry_set_loader(
    NfcProtocolRegistryLoader loader,
    NfcProtocolRegistryUnloader unloader,
    void* context);

/**
 * @brief Register a protocol's implementation.
 *
 * Registering a protocol that is already registered replaces the previous entry.
 *
 * @param[in] protocol identifier of the protocol being registered.
 * @param[in] vtable pointer to a statically allocated vtable. Not copied.
 */
void nfc_protocol_registry_register(NfcProtocol protocol, const NfcProtocolVtable* vtable);

/**
 * @brief Register every protocol that is compiled into this binary.
 *
 * Called once during startup, before any lookup.
 */
void nfc_protocol_registry_register_builtins(void);

/**
 * @brief Drop a plugin-provided protocol's implementation but keep its users.
 *
 * For swapping one build of a protocol's plugin for another (full vs
 * emulate-only) while an NfcDevice still holds that protocol's data: the data is
 * plain heap memory, so the replacement's device ops take it over. The caller
 * must register the replacement (or the original) before anything resolves the
 * protocol again. Builtins cannot be unregistered.
 */
void nfc_protocol_registry_unregister(NfcProtocol protocol);

/**
 * @brief Mark a protocol as being in use, pinning it in memory.
 *
 * Balanced by nfc_protocol_registry_release(). A protocol that is in use is
 * never reclaimed, so a running poller or listener cannot have the code it is
 * executing unloaded from under it.
 *
 * @param[in] protocol identifier of the protocol being used.
 */
void nfc_protocol_registry_acquire(NfcProtocol protocol);

/**
 * @brief Release a protocol acquired with nfc_protocol_registry_acquire().
 *
 * Dropping the last user does not unload anything by itself; it only makes the
 * protocol eligible for nfc_protocol_registry_reclaim().
 *
 * @param[in] protocol identifier of the protocol no longer being used.
 */
void nfc_protocol_registry_release(NfcProtocol protocol);

/**
 * @brief Unload every plugin-provided protocol that nothing is using.
 *
 * Protocols compiled into the binary are never affected. Called when a load
 * runs out of memory, and when scanning finishes and the protocols that were
 * only probed are no longer interesting.
 *
 * @returns number of protocols unloaded.
 */
size_t nfc_protocol_registry_reclaim(void);

/**
 * @brief Check whether a protocol is registered, without trying to load it.
 *
 * @param[in] protocol identifier of the protocol in question.
 * @returns true if the protocol is available right now.
 */
bool nfc_protocol_registry_is_registered(NfcProtocol protocol);

/**
 * @brief Get a protocol's device interface, loading the protocol if needed.
 *
 * @param[in] protocol identifier of the protocol in question.
 * @returns pointer to the device interface, or NULL if unavailable.
 */
const NfcDeviceBase* nfc_protocol_registry_get_device(NfcProtocol protocol);

/**
 * @brief Get a protocol's poller interface, loading the protocol if needed.
 *
 * @param[in] protocol identifier of the protocol in question.
 * @returns pointer to the poller interface, or NULL if the protocol cannot be polled.
 */
const NfcPollerBase* nfc_protocol_registry_get_poller(NfcProtocol protocol);

/**
 * @brief Get a protocol's listener interface, loading the protocol if needed.
 *
 * @param[in] protocol identifier of the protocol in question.
 * @returns pointer to the listener interface, or NULL if the protocol cannot be emulated.
 */
const NfcListenerBase* nfc_protocol_registry_get_listener(NfcProtocol protocol);

/**
 * @brief Install (or clear, with NULL) a detect-only poller for a protocol.
 *
 * Detect-only pollers come from nfc_scan.fal: alloc/free/detect with no run().
 * They let the scanner identify a card without loading the protocol's plugin.
 */
void nfc_protocol_registry_set_detect_poller(NfcProtocol protocol, const NfcPollerBase* poller);

/**
 * @brief Poller interface to use while scanning. Never loads anything.
 *
 * Returns the full poller if the protocol is already registered (compiled in,
 * or its plugin is mapped), otherwise the detect-only poller, otherwise NULL.
 * Called from the scanner thread, so it must not touch the plugin loader.
 */
const NfcPollerBase* nfc_protocol_registry_get_detect_poller(NfcProtocol protocol);

#ifdef __cplusplus
}
#endif
