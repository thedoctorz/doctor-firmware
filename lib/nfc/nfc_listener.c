#include "nfc_listener.h"

#include <nfc/protocols/nfc_protocol_registry.h>
#include <nfc/nfc_device_i.h>

#include <furi.h>

typedef struct NfcListenerListElement {
    NfcProtocol protocol;
    NfcGenericInstance* listener;
    const NfcListenerBase* listener_api;
    struct NfcListenerListElement* child;
} NfcListenerListElement;

typedef struct {
    NfcListenerListElement* head;
    NfcListenerListElement* tail;
} NfcListenerList;

struct NfcListener {
    NfcProtocol protocol;
    Nfc* nfc;
    NfcListenerList list;
    NfcDevice* nfc_dev;
};

static bool nfc_listener_protocol_available(NfcProtocol protocol) {
    for(NfcProtocol p = protocol; p != NfcProtocolInvalid; p = nfc_protocol_get_parent(p)) {
        if(nfc_protocol_registry_get_listener(p) == NULL) return false;
    }
    return true;
}

static void nfc_listener_list_alloc(NfcListener* instance) {
    instance->list.head = malloc(sizeof(NfcListenerListElement));
    instance->list.head->protocol = instance->protocol;

    instance->list.head->listener_api = nfc_protocol_registry_get_listener(instance->protocol);
    instance->list.head->child = NULL;
    instance->list.tail = instance->list.head;

    // Build linked list
    do {
        NfcProtocol parent_protocol = nfc_protocol_get_parent(instance->list.head->protocol);
        if(parent_protocol == NfcProtocolInvalid) break;

        NfcListenerListElement* parent = malloc(sizeof(NfcListenerListElement));
        parent->protocol = parent_protocol;
        parent->listener_api = nfc_protocol_registry_get_listener(parent_protocol);
        parent->child = instance->list.head;

        instance->list.head = parent;
    } while(true);

    // Pin the whole chain: the listener runs code that lives in these plugins,
    // so none of them may be reclaimed until it is freed.
    for(NfcListenerListElement* e = instance->list.head; e != NULL; e = e->child) {
        nfc_protocol_registry_acquire(e->protocol);
    }

    // Allocate listener instances
    NfcListenerListElement* iter = instance->list.head;
    NfcDeviceData* data_tmp = nfc_device_get_data_ptr(instance->nfc_dev, iter->protocol);
    iter->listener = iter->listener_api->alloc(instance->nfc, data_tmp);

    do {
        if(iter->child == NULL) break;
        data_tmp = nfc_device_get_data_ptr(instance->nfc_dev, iter->child->protocol);
        iter->child->listener = iter->child->listener_api->alloc(iter->listener, data_tmp);
        iter->listener_api->set_callback(
            iter->listener, iter->child->listener_api->run, iter->child->listener);

        iter = iter->child;
    } while(true);
}

static void nfc_listener_list_free(NfcListener* instance) {
    for(NfcListenerListElement* e = instance->list.head; e != NULL; e = e->child) {
        nfc_protocol_registry_release(e->protocol);
    }

    // Free listener instances
    do {
        instance->list.head->listener_api->free(instance->list.head->listener);
        NfcListenerListElement* child = instance->list.head->child;
        free(instance->list.head);
        if(child == NULL) break;
        instance->list.head = child;
    } while(true);
}

NfcListener* nfc_listener_alloc(Nfc* nfc, NfcProtocol protocol, const NfcDeviceData* data) {
    furi_check(nfc);
    furi_check(protocol < NfcProtocolNum);
    furi_check(data);

    if(!nfc_listener_protocol_available(protocol)) return NULL;

    NfcListener* instance = malloc(sizeof(NfcListener));
    instance->nfc = nfc;
    instance->protocol = protocol;
    instance->nfc_dev = nfc_device_alloc();
    nfc_device_set_data(instance->nfc_dev, protocol, data);
    nfc_listener_list_alloc(instance);

    return instance;
}

void nfc_listener_free(NfcListener* instance) {
    furi_check(instance);

    nfc_listener_list_free(instance);
    nfc_device_free(instance->nfc_dev);
    free(instance);
}

NfcCommand nfc_listener_start_callback(NfcEvent event, void* context) {
    furi_assert(context);

    NfcListener* instance = context;
    furi_assert(instance->list.head);

    NfcCommand command = NfcCommandContinue;
    NfcGenericEvent generic_event = {
        .protocol = NfcProtocolInvalid,
        .instance = instance->nfc,
        .event_data = &event,
    };

    NfcListenerListElement* head_listener = instance->list.head;
    command = head_listener->listener_api->run(generic_event, head_listener->listener);

    return command;
}

void nfc_listener_start(NfcListener* instance, NfcGenericCallback callback, void* context) {
    furi_check(instance);

    NfcListenerListElement* tail_element = instance->list.tail;
    tail_element->listener_api->set_callback(tail_element->listener, callback, context);
    nfc_start(instance->nfc, nfc_listener_start_callback, instance);
}

void nfc_listener_stop(NfcListener* instance) {
    furi_check(instance);

    nfc_stop(instance->nfc);
}

NfcProtocol nfc_listener_get_protocol(const NfcListener* instance) {
    furi_check(instance);

    return instance->protocol;
}

const NfcDeviceData* nfc_listener_get_data(const NfcListener* instance, NfcProtocol protocol) {
    furi_check(instance);
    furi_check(instance->protocol == protocol);

    NfcListenerListElement* tail_element = instance->list.tail;
    return tail_element->listener_api->get_data(tail_element->listener);
}
