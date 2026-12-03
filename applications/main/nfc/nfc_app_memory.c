#include "nfc_app_i.h"

#include <furi.h>

#define TAG "NfcAppMemory"

bool nfc_app_ensure_dict_attack(NfcApp* instance) {
    furi_check(instance);
    if(instance->dict_attack) {
        return true;
    }

    instance->dict_attack = dict_attack_alloc();
    if(!instance->dict_attack) {
        FURI_LOG_E(TAG, "Failed to allocate dict attack view");
        return false;
    }

    view_dispatcher_add_view(
        instance->view_dispatcher, NfcViewDictAttack, dict_attack_get_view(instance->dict_attack));
    return true;
}

void nfc_app_release_dict_attack(NfcApp* instance) {
    furi_check(instance);
    if(!instance->dict_attack) {
        return;
    }

    view_dispatcher_remove_view(instance->view_dispatcher, NfcViewDictAttack);
    dict_attack_free(instance->dict_attack);
    instance->dict_attack = NULL;
}

bool nfc_app_ensure_detect_reader(NfcApp* instance) {
    furi_check(instance);
    if(instance->detect_reader) {
        return true;
    }

    instance->detect_reader = detect_reader_alloc();
    if(!instance->detect_reader) {
        FURI_LOG_E(TAG, "Failed to allocate detect reader view");
        return false;
    }

    view_dispatcher_add_view(
        instance->view_dispatcher,
        NfcViewDetectReader,
        detect_reader_get_view(instance->detect_reader));
    return true;
}

void nfc_app_release_detect_reader(NfcApp* instance) {
    furi_check(instance);
    if(!instance->detect_reader) {
        return;
    }

    view_dispatcher_remove_view(instance->view_dispatcher, NfcViewDetectReader);
    detect_reader_free(instance->detect_reader);
    instance->detect_reader = NULL;
}

bool nfc_app_ensure_loading_label(NfcApp* instance) {
    furi_check(instance);
    if(instance->loading_label) {
        return true;
    }

    instance->loading_label = loading_label_alloc();
    if(!instance->loading_label) {
        FURI_LOG_E(TAG, "Failed to allocate loading label view");
        return false;
    }

    view_dispatcher_add_view(
        instance->view_dispatcher,
        NfcViewLoadingLabel,
        loading_label_get_view(instance->loading_label));
    return true;
}

void nfc_app_release_loading_label(NfcApp* instance) {
    furi_check(instance);
    if(!instance->loading_label) {
        return;
    }

    view_dispatcher_remove_view(instance->view_dispatcher, NfcViewLoadingLabel);
    loading_label_free(instance->loading_label);
    instance->loading_label = NULL;
}

bool nfc_app_ensure_iso14443_3a_edit_data(NfcApp* instance) {
    furi_check(instance);
    if(instance->iso14443_3a_edit_data) {
        return true;
    }

    instance->iso14443_3a_edit_data = iso14443_3a_alloc();
    if(!instance->iso14443_3a_edit_data) {
        FURI_LOG_E(TAG, "Failed to allocate ISO14443-3A edit data");
        return false;
    }

    return true;
}

void nfc_app_ensure_protocol_helpers(NfcApp* instance, NfcProtocol protocol) {
    furi_check(instance);
    // Protocol-specific helpers (key cache, auth, slix unlock) live in the
    // protocol plugin. Loading the plugin runs its prepare() callback.
    nfc_protocol_support_ensure(protocol, instance);
}

void nfc_app_release_idle_resources(NfcApp* instance) {
    furi_check(instance);

    nfc_app_release_dict_attack(instance);
    nfc_app_release_detect_reader(instance);
    nfc_app_release_loading_label(instance);

    if(instance->iso14443_3a_edit_data) {
        iso14443_3a_free(instance->iso14443_3a_edit_data);
        instance->iso14443_3a_edit_data = NULL;
    }
}

void nfc_app_stop_poller(NfcApp* instance) {
    furi_check(instance);
    if(!instance->poller) {
        return;
    }

    nfc_poller_stop(instance->poller);
    nfc_poller_free(instance->poller);
    instance->poller = NULL;
}

bool nfc_app_alloc_poller(NfcApp* instance, NfcProtocol protocol) {
    furi_check(instance);

    nfc_app_stop_poller(instance);
    instance->poller = nfc_poller_alloc(instance->nfc, protocol);
    if(!instance->poller) {
        FURI_LOG_E(TAG, "Failed to alloc poller for %s", nfc_protocol_get_name(protocol));
        return false;
    }

    return true;
}

bool nfc_app_alloc_listener(NfcApp* instance, NfcProtocol protocol, const NfcDeviceData* data) {
    furi_check(instance);
    furi_check(data);

    nfc_app_stop_listener(instance);
    instance->listener = nfc_listener_alloc(instance->nfc, protocol, data);
    if(!instance->listener) {
        FURI_LOG_E(TAG, "Failed to alloc listener for %s", nfc_protocol_get_name(protocol));
        return false;
    }

    return true;
}

void nfc_app_stop_listener(NfcApp* instance) {
    furi_check(instance);
    if(!instance->listener) {
        return;
    }

    nfc_listener_stop(instance->listener);
    nfc_listener_free(instance->listener);
    instance->listener = NULL;
}

void nfc_app_stop_scanner(NfcApp* instance) {
    furi_check(instance);
    if(!instance->scanner) {
        return;
    }

    nfc_scanner_stop(instance->scanner);
    nfc_scanner_free(instance->scanner);
    instance->scanner = NULL;
}

void nfc_app_stop_timer(NfcApp* instance) {
    furi_check(instance);
    if(!instance->timer) {
        return;
    }

    furi_timer_stop(instance->timer);
    furi_timer_free(instance->timer);
    instance->timer = NULL;
}
