#include "subghz_history.h"
#include <lib/subghz/blocks/generic.h>
#include <lib/subghz/encoder_plugin.h>
#include <lib/subghz/receiver.h>
#include <lib/subghz/protocols/princeton.h>
#include <lib/subghz/protocols/kia_v3_v4.h>
#include <lib/subghz/protocols/keeloq.h>

#include <furi.h>
#include <string.h>
#include <stdatomic.h>
#include <flipper_format/flipper_format_i.h>
#include <toolbox/stream/stream.h>
#include <toolbox/stream/string_stream_i.h>

#define SUBGHZ_HISTORY_MAX           255
#define SUBGHZ_HISTORY_CHUNK_SIZE    8
#define SUBGHZ_HISTORY_FREE_HEAP     16384
#define SUBGHZ_HISTORY_FREE_BLOCK    8192
#define SUBGHZ_HISTORY_TRIM_HEADROOM 2048
#define TAG                          "SubGhzHistory"
typedef struct {
    SubGhzRadioPreset preset;
    size_t references;
    uint8_t* header;
    size_t header_size;
} SubGhzHistoryPreset;

static SubGhzRadioPreset* subghz_history_preset_copy(const SubGhzRadioPreset* preset) {
    SubGhzHistoryPreset* shared = malloc(sizeof(SubGhzHistoryPreset));
    shared->references = 1;
    shared->preset.frequency = preset->frequency;
    shared->preset.name = furi_string_alloc_set(preset->name);
    shared->preset.data_size = preset->data_size;
    shared->preset.data = NULL;
    shared->header = NULL;
    shared->header_size = 0;
    if(preset->data && preset->data_size) {
        shared->preset.data = malloc(preset->data_size);
        memcpy(shared->preset.data, preset->data, preset->data_size);
    }
    return &shared->preset;
}

static void subghz_history_preset_release(SubGhzRadioPreset* preset) {
    SubGhzHistoryPreset* shared = (SubGhzHistoryPreset*)preset;
    furi_assert(shared->references);
    if(--shared->references) return;
    furi_string_free(preset->name);
    free(preset->data);
    free(shared->header);
    free(shared);
}

static void subghz_history_preset_drop_header(SubGhzRadioPreset* preset) {
    SubGhzHistoryPreset* shared = (SubGhzHistoryPreset*)preset;
    free(shared->header);
    shared->header = NULL;
    shared->header_size = 0;
}

static bool subghz_history_write_header(FlipperFormat* ff, SubGhzRadioPreset* preset) {
    return subghz_block_generic_serialize_preset(ff, preset);
}

static const uint8_t* subghz_history_preset_header(SubGhzRadioPreset* preset, size_t* size) {
    SubGhzHistoryPreset* shared = (SubGhzHistoryPreset*)preset;
    if(!shared->header) {
        FlipperFormat* ff = flipper_format_string_alloc();
        if(subghz_history_write_header(ff, preset)) {
            Stream* stream = flipper_format_get_raw_stream(ff);
            const size_t len = stream_size(stream);
            if(len) {
                shared->header = malloc(len);
                memcpy(shared->header, string_stream_data(stream), len);
                shared->header_size = len;
            }
        }
        flipper_format_free(ff);
    }
    *size = shared->header_size;
    return shared->header;
}

struct SubGhzHistoryLabel {
    atomic_uint references;
    char text[];
};

static SubGhzHistoryLabel* subghz_history_label_alloc(const FuriString* text) {
    const size_t size = furi_string_size(text) + 1;
    SubGhzHistoryLabel* label = malloc(sizeof(SubGhzHistoryLabel) + size);
    atomic_init(&label->references, 1);
    memcpy(label->text, furi_string_get_cstr(text), size);
    return label;
}

const char* subghz_history_label_text(const SubGhzHistoryLabel* label) {
    return label->text;
}

void subghz_history_label_release(SubGhzHistoryLabel* label) {
    if(atomic_fetch_sub_explicit(&label->references, 1, memory_order_acq_rel) == 1) free(label);
}

typedef struct {
    SubGhzHistoryLabel* label;
    FlipperFormat* flipper_string;
    uint8_t* serialized;
    size_t serialized_size;
    size_t received_size;
    bool header_stripped;
    uint8_t type;
    uint8_t source; // dual RX radio source marker: 0 = internal, 1 = external

    const SubGhzProtocol* protocol;
    SubGhzHistoryButtonIcon button_icon;
    SubGhzRadioPreset* preset;
    DateTime datetime;
} SubGhzHistoryItem;

static void subghz_history_item_free_format(SubGhzHistoryItem* item) {
    if(item->flipper_string) flipper_format_free(item->flipper_string);
    free(item->serialized);
}

static FlipperFormat* subghz_history_item_format(SubGhzHistoryItem* item) {
    if(!item->flipper_string && item->serialized) {
        FlipperFormat* ff = flipper_format_string_alloc();
        Stream* stream = flipper_format_get_raw_stream(ff);
        if(item->header_stripped) {
            if(!subghz_history_write_header(ff, item->preset)) {
                flipper_format_free(ff);
                return NULL;
            }
            stream_seek(stream, 0, StreamOffsetFromEnd);
        }
        stream_write(stream, item->serialized, item->serialized_size);
        flipper_format_rewind(ff);
        item->flipper_string = ff;
        free(item->serialized);
        item->serialized = NULL;
        item->serialized_size = 0;
        item->header_stripped = false;
    }
    return item->flipper_string;
}

static bool subghz_history_item_pack(SubGhzHistoryItem* item, Stream* stream) {
    const size_t size = stream_size(stream);
    if(!size) return false;
    size_t header_size = 0;
    const uint8_t* header = subghz_history_preset_header(item->preset, &header_size);
    const uint8_t* data = string_stream_data(stream);
    const bool strip = header && header_size < size && !memcmp(data, header, header_size);
    const size_t offset = strip ? header_size : 0;
    const size_t keep = size - offset;
    if(memmgr_heap_get_max_free_block() < keep + 8) return false;
    uint8_t* blob = malloc(keep);
    memcpy(blob, data + offset, keep);
    item->serialized = blob;
    item->serialized_size = keep;
    item->header_stripped = strip;
    return true;
}

typedef struct {
    SubGhzHistoryItem*
        chunks[(SUBGHZ_HISTORY_MAX + SUBGHZ_HISTORY_CHUNK_SIZE - 1) / SUBGHZ_HISTORY_CHUNK_SIZE];
    size_t size;
} SubGhzHistoryItemArray[1];
typedef SubGhzHistoryItemArray SubGhzHistoryItemArray_t;

static void SubGhzHistoryItemArray_init(SubGhzHistoryItemArray_t data) {
    memset(data, 0, sizeof(SubGhzHistoryItemArray));
}
static size_t SubGhzHistoryItemArray_size(SubGhzHistoryItemArray_t data) {
    return data->size;
}
static SubGhzHistoryItem* SubGhzHistoryItemArray_get(SubGhzHistoryItemArray_t data, size_t index) {
    furi_check(index < data->size);
    return &data->chunks[index / SUBGHZ_HISTORY_CHUNK_SIZE][index % SUBGHZ_HISTORY_CHUNK_SIZE];
}
static SubGhzHistoryItem* SubGhzHistoryItemArray_push_raw(SubGhzHistoryItemArray_t data) {
    furi_check(data->size < SUBGHZ_HISTORY_MAX);
    size_t chunk = data->size / SUBGHZ_HISTORY_CHUNK_SIZE;
    if(!data->chunks[chunk])
        data->chunks[chunk] = malloc(sizeof(SubGhzHistoryItem) * SUBGHZ_HISTORY_CHUNK_SIZE);
    data->size++;
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(data, data->size - 1);
    memset(item, 0, sizeof(*item));
    return item;
}
static void SubGhzHistoryItemArray_clear(SubGhzHistoryItemArray_t data) {
    for(size_t i = 0; i < COUNT_OF(data->chunks); i++)
        free(data->chunks[i]);
    SubGhzHistoryItemArray_init(data);
}
static void SubGhzHistoryItemArray_reset(SubGhzHistoryItemArray_t data) {
    SubGhzHistoryItemArray_clear(data);
}
static void
    SubGhzHistoryItemArray_remove_v(SubGhzHistoryItemArray_t data, size_t first, size_t last) {
    furi_check(last == first + 1 && last <= data->size);
    for(size_t i = first; i + 1 < data->size; i++)
        *SubGhzHistoryItemArray_get(data, i) = *SubGhzHistoryItemArray_get(data, i + 1);
    memset(SubGhzHistoryItemArray_get(data, data->size - 1), 0, sizeof(SubGhzHistoryItem));
    data->size--;
    if(data->size % SUBGHZ_HISTORY_CHUNK_SIZE == 0) {
        size_t empty = data->size / SUBGHZ_HISTORY_CHUNK_SIZE;
        free(data->chunks[empty]);
        data->chunks[empty] = NULL;
    }
}

typedef struct {
    SubGhzHistoryItemArray_t data;
} SubGhzHistoryStruct;

struct SubGhzHistory {
    FuriMutex* format_mutex;
    FlipperFormat* receive_format;
    uint16_t last_index_write;
    uint32_t last_air_time[2];
    uint8_t last_hash[2];
    bool last_hash_set[2];
    FuriString* tmp_string;
    FuriString* item_fmt;
    SubGhzHistoryStruct* history;
    void* tx_reserve;
    size_t tx_reserved;
    size_t tx_wanted;

    // GPS geotag applied to newly added items
    bool gps_valid;
    float gps_latitude;
    float gps_longitude;
};

typedef struct {
    const char* protocol;
    uint16_t budget;
    uint16_t plugin_headroom;
} SubGhzHistoryTxBudget;

#define SUBGHZ_HISTORY_TX_BUDGET_DEFAULT 2560
#define SUBGHZ_HISTORY_TX_BUDGET_MAX     18432

static const SubGhzHistoryTxBudget subghz_history_tx_budgets[] = {
    {.protocol = "Toyota Lexus", .budget = 10496},
    {.protocol = "Nice FloR-S", .budget = 9472},
    {.protocol = "RAW", .budget = 16384},
    {.protocol = "Honda Rollback", .budget = 16384},
    {.protocol = "Datsun Lada",
     .budget = 14848,
     .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "BinRAW", .budget = 14848},
    {.protocol = "Mercedes V1",
     .budget = 14336,
     .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Ford V2", .budget = 12544, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "VAG", .budget = 10240},
    {.protocol = "KeeLoq", .budget = 10240},
    {.protocol = "Honda V1", .budget = 10240, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "BMW", .budget = 10240, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Kia V6", .budget = 9728},
    {.protocol = "Hormann HSM", .budget = 9472},
    {.protocol = "Renault V1",
     .budget = 9216,
     .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK + SUBGHZ_ENCODER_PLUGIN_EXTRA_HEAP},
    {.protocol = "CAME TWEE", .budget = 8192},
    {.protocol = "Ford V1", .budget = 6400, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Power Smart", .budget = 6144},
    {.protocol = "Kia V0", .budget = 6144, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Honda V2", .budget = 6144, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Ford V0", .budget = 6144, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "CAME Atomo", .budget = 6144},
    {.protocol = "Kia V7", .budget = 5888, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Kia V1", .budget = 5632, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Beninca ARC", .budget = 5376},
    {.protocol = "Mercedes V0", .budget = 4864},
    {.protocol = "Mazda V2", .budget = 4608, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Somfy Keytis", .budget = 4352},
    {.protocol = "Renault V0", .budget = 4352, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Somfy Telis", .budget = 4096},
    {.protocol = "KingGates Stylo4k", .budget = 4096},
    {.protocol = "Chrysler V0", .budget = 4096, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Alutech AT-4N", .budget = 4096},
    {.protocol = "Urmet", .budget = 3840},
    {.protocol = "Nero Radio", .budget = 3840, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Security+ 2.0", .budget = 3584},
    {.protocol = "Mazda V0", .budget = 3584, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "BelKorn", .budget = 3584},
    {.protocol = "Subaru", .budget = 3328, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "PSA", .budget = 4352, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Honda Static",
     .budget = 3328,
     .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Revers_RB2", .budget = 3072},
    {.protocol = "Nero Sketch", .budget = 3072},
    {.protocol = "Marantec24", .budget = 3072},
    {.protocol = "Marantec", .budget = 3072},
    {.protocol = "Magellan", .budget = 3072},
    {.protocol = "Jarolift", .budget = 3072},
    {.protocol = "Intertechno_V3", .budget = 3072},
    {.protocol = "GangQi", .budget = 3072},
    {.protocol = "Feron", .budget = 3072},
    {.protocol = "Faac SLH", .budget = 3072},
    {.protocol = "Allstar Firefly", .budget = 3072},
    {.protocol = "Kia V3/V4", .budget = 2816},
    {.protocol = "Fiat V0",
     .budget = 6144,
     .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK + SUBGHZ_ENCODER_PLUGIN_EXTRA_HEAP},
    {.protocol = "Fiat V1",
     .budget = 2560,
     .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK + SUBGHZ_ENCODER_PLUGIN_EXTRA_HEAP},
    {.protocol = "Fiat V2", .budget = 2560, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Hitag2",
     .budget = 9216,
     .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK + SUBGHZ_ENCODER_PLUGIN_EXTRA_HEAP},
    {.protocol = "Kia V2", .budget = 3328, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
    {.protocol = "Subaru V1", .budget = 3072, .plugin_headroom = SUBGHZ_ENCODER_PLUGIN_MIN_BLOCK},
};

static size_t subghz_history_tx_budget_for(const char* protocol, bool include_plugin) {
    if(!protocol) return SUBGHZ_HISTORY_TX_BUDGET_MAX;
    for(size_t i = 0; i < COUNT_OF(subghz_history_tx_budgets); i++) {
        if(!strcmp(protocol, subghz_history_tx_budgets[i].protocol))
            return subghz_history_tx_budgets[i].budget +
                   (include_plugin ? subghz_history_tx_budgets[i].plugin_headroom : 0);
    }
    return SUBGHZ_HISTORY_TX_BUDGET_DEFAULT;
}

size_t subghz_history_tx_budget(const char* protocol) {
    return subghz_history_tx_budget_for(protocol, false);
}

static bool subghz_history_reserve_locked(SubGhzHistory* instance, size_t wanted) {
    instance->tx_wanted = MAX(instance->tx_wanted, wanted);
    if(instance->tx_reserved >= wanted) return true;
    const size_t previous = instance->tx_reserved;
    free(instance->tx_reserve);
    instance->tx_reserve = NULL;
    instance->tx_reserved = 0;
    furi_kernel_lock();
    const size_t free_heap = memmgr_get_free_heap();
    const size_t largest_block = memmgr_heap_get_max_free_block();
    const size_t headroom = SUBGHZ_HISTORY_FREE_HEAP + 2048;
    size_t reserve = wanted;
    if(largest_block < wanted + 8 || free_heap < wanted + headroom) reserve = previous;
    if(reserve && largest_block >= reserve + 8 && free_heap >= reserve + headroom) {
        instance->tx_reserve = malloc(reserve);
        instance->tx_reserved = reserve;
    }
    furi_kernel_unlock();
    return instance->tx_reserved >= wanted;
}

void subghz_history_tx_release(SubGhzHistory* instance) {
    if(!instance) return;
    furi_mutex_acquire(instance->format_mutex, FuriWaitForever);
    free(instance->tx_reserve);
    instance->tx_reserve = NULL;
    instance->tx_reserved = 0;
    furi_mutex_release(instance->format_mutex);
}

void subghz_history_tx_restore(SubGhzHistory* instance) {
    if(!instance || !instance->tx_wanted) return;
    furi_mutex_acquire(instance->format_mutex, FuriWaitForever);
    subghz_history_reserve_locked(instance, instance->tx_wanted);
    furi_mutex_release(instance->format_mutex);
}

SubGhzHistory* subghz_history_alloc(void) {
    SubGhzHistory* instance = malloc(sizeof(SubGhzHistory));
    instance->format_mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    instance->receive_format = NULL;
    instance->tmp_string = furi_string_alloc();
    instance->item_fmt = furi_string_alloc();
    instance->history = malloc(sizeof(SubGhzHistoryStruct));
    SubGhzHistoryItemArray_init(instance->history->data);

    instance->last_index_write = 0;
    instance->tx_reserve = NULL;
    instance->tx_reserved = instance->tx_wanted = 0;
    instance->gps_valid = false;
    instance->gps_latitude = 0;
    instance->gps_longitude = 0;
    return instance;
}

void subghz_history_set_location(
    SubGhzHistory* instance,
    bool valid,
    float latitude,
    float longitude) {
    furi_assert(instance);
    instance->gps_valid = valid;
    instance->gps_latitude = latitude;
    instance->gps_longitude = longitude;
}

void subghz_history_free(SubGhzHistory* instance) {
    furi_assert(instance);
    if(instance->receive_format) flipper_format_free(instance->receive_format);
    furi_string_free(instance->tmp_string);
    furi_string_free(instance->item_fmt);
    for(size_t item_index = 0; item_index < SubGhzHistoryItemArray_size(instance->history->data);
        item_index++) {
        SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, item_index);
        subghz_history_label_release(item->label);
        subghz_history_preset_release(item->preset);
        subghz_history_item_free_format(item);
        item->type = 0;
    }
    SubGhzHistoryItemArray_clear(instance->history->data);
    free(instance->history);
    free(instance->tx_reserve);
    furi_mutex_free(instance->format_mutex);
    free(instance);
}

uint32_t subghz_history_get_frequency(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item->preset->frequency;
}

SubGhzRadioPreset* subghz_history_get_radio_preset(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    furi_mutex_acquire(instance->format_mutex, FuriWaitForever);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    item->received_size = 0;
    subghz_history_item_format(item);
    SubGhzHistoryPreset* shared = (SubGhzHistoryPreset*)item->preset;
    if(shared->references > 1) {
        SubGhzRadioPreset* copy = subghz_history_preset_copy(item->preset);
        subghz_history_preset_release(item->preset);
        item->preset = copy;
    }
    subghz_history_preset_drop_header(item->preset);
    furi_mutex_release(instance->format_mutex);
    return item->preset;
}

const char* subghz_history_get_preset(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return furi_string_get_cstr(item->preset->name);
}

void subghz_history_reset(SubGhzHistory* instance) {
    furi_assert(instance);
    furi_string_reset(instance->tmp_string);
    for(size_t item_index = 0; item_index < SubGhzHistoryItemArray_size(instance->history->data);
        item_index++) {
        SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, item_index);
        subghz_history_label_release(item->label);
        subghz_history_preset_release(item->preset);
        subghz_history_item_free_format(item);
        item->type = 0;
    }
    SubGhzHistoryItemArray_reset(instance->history->data);
    free(instance->tx_reserve);
    instance->tx_reserve = NULL;
    instance->tx_reserved = instance->tx_wanted = 0;
    instance->last_index_write = 0;
    instance->last_hash_set[0] = instance->last_hash_set[1] = false;
}

void subghz_history_delete_item(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    furi_mutex_acquire(instance->format_mutex, FuriWaitForever);

    if(idx < SubGhzHistoryItemArray_size(instance->history->data)) {
        SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
        subghz_history_label_release(item->label);
        subghz_history_preset_release(item->preset);
        subghz_history_item_free_format(item);
        item->type = 0;
        SubGhzHistoryItemArray_remove_v(instance->history->data, idx, idx + 1);
        instance->last_index_write--;
        size_t wanted = 0;
        for(size_t i = 0; i < instance->last_index_write; i++) {
            const SubGhzProtocol* protocol =
                SubGhzHistoryItemArray_get(instance->history->data, i)->protocol;
            if(protocol->flag & SubGhzProtocolFlag_Send)
                wanted = MAX(wanted, subghz_history_tx_budget_for(protocol->name, true));
        }
        if(wanted < instance->tx_wanted) {
            free(instance->tx_reserve);
            instance->tx_reserve = NULL;
            instance->tx_reserved = 0;
            instance->tx_wanted = wanted;
            if(wanted) subghz_history_reserve_locked(instance, wanted);
        }
    }
    furi_mutex_release(instance->format_mutex);
}

uint16_t subghz_history_get_item(SubGhzHistory* instance) {
    furi_assert(instance);
    return instance->last_index_write;
}

const SubGhzProtocol* subghz_history_get_protocol(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    if(idx >= instance->last_index_write) return NULL;
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item->protocol;
}

uint8_t subghz_history_get_type_protocol(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item->type;
}

SubGhzHistoryButtonIcon subghz_history_get_button_icon(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item ? item->button_icon : SubGhzHistoryButtonIconDefault;
}

uint8_t subghz_history_get_source(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    return item ? item->source : 0;
}

const char* subghz_history_get_protocol_name(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    if(!item) return "";
    if(item->flipper_string) {
        flipper_format_rewind(item->flipper_string);
        if(!flipper_format_read_string(item->flipper_string, "Protocol", instance->tmp_string)) {
            furi_string_reset(instance->tmp_string);
        }
        return furi_string_get_cstr(instance->tmp_string);
    }
    return item->protocol ? item->protocol->name : "";
}

DateTime subghz_history_get_datetime(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    if(item) {
        return item->datetime;
    } else {
        return (DateTime){};
    }
}

void subghz_history_compact(SubGhzHistory* instance) {
    furi_assert(instance);
    furi_mutex_acquire(instance->format_mutex, FuriWaitForever);
    for(size_t i = 0; i < SubGhzHistoryItemArray_size(instance->history->data); i++) {
        SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, i);
        if(!item->flipper_string || item->serialized) continue;
        Stream* stream = flipper_format_get_raw_stream(item->flipper_string);
        if(!subghz_history_item_pack(item, stream)) continue;
        flipper_format_free(item->flipper_string);
        item->flipper_string = NULL;
    }
    furi_mutex_release(instance->format_mutex);
}

FlipperFormat* subghz_history_get_raw_data(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    item->received_size = 0;
    if(subghz_history_item_format(item)) {
        return item->flipper_string;
    } else {
        return NULL;
    }
}

FlipperFormat* subghz_history_get_raw_data_copy(SubGhzHistory* instance, uint16_t idx) {
    furi_assert(instance);
    FlipperFormat* copy = flipper_format_string_alloc();
    bool copied = false;

    furi_mutex_acquire(instance->format_mutex, FuriWaitForever);
    if(idx < instance->last_index_write) {
        SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
        if(item->serialized) {
            Stream* stream = flipper_format_get_raw_stream(copy);
            copied = !item->header_stripped || subghz_history_write_header(copy, item->preset);
            if(copied && item->header_stripped) stream_seek(stream, 0, StreamOffsetFromEnd);
            copied = copied && stream_write(stream, item->serialized, item->serialized_size) ==
                                   item->serialized_size;
        } else if(item->flipper_string) {
            Stream* source = flipper_format_get_raw_stream(item->flipper_string);
            const size_t position = stream_tell(source);
            const size_t size = stream_size(source);
            copied = size && stream_copy_full(source, flipper_format_get_raw_stream(copy)) == size;
            stream_seek(source, position, StreamOffsetFromStart);
        }
    }
    furi_mutex_release(instance->format_mutex);

    if(!copied) {
        flipper_format_free(copy);
        copy = NULL;
    }
    return copy;
}
bool subghz_history_get_text_space_left(SubGhzHistory* instance, FuriString* output) {
    furi_assert(instance);
    if(memmgr_get_free_heap() < SUBGHZ_HISTORY_FREE_HEAP ||
       memmgr_heap_get_max_free_block() < SUBGHZ_HISTORY_FREE_BLOCK) {
        if(output != NULL) furi_string_printf(output, "  RAM almost FULL");
        return true;
    }
    if(instance->last_index_write == SUBGHZ_HISTORY_MAX) {
        if(output != NULL) furi_string_printf(output, "   Memory is FULL");
        return true;
    }
    if(output != NULL) furi_string_printf(output, "#%u", instance->last_index_write);
    return false;
}

bool subghz_history_needs_memory_trim(SubGhzHistory* instance) {
    furi_assert(instance);
    return memmgr_get_free_heap() < SUBGHZ_HISTORY_FREE_HEAP + SUBGHZ_HISTORY_TRIM_HEADROOM ||
           memmgr_heap_get_max_free_block() < SUBGHZ_HISTORY_FREE_BLOCK ||
           instance->last_index_write >= SUBGHZ_HISTORY_MAX;
}

uint16_t subghz_history_get_last_index(SubGhzHistory* instance) {
    return instance->last_index_write;
}
SubGhzHistoryLabel* subghz_history_acquire_label(SubGhzHistory* instance, uint16_t idx) {
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, idx);
    atomic_fetch_add_explicit(&item->label->references, 1, memory_order_relaxed);
    return item->label;
}
static bool subghz_history_read_string(FlipperFormat* ff, const char* key, FuriString* value) {
    flipper_format_rewind(ff);
    return flipper_format_read_string(ff, key, value);
}

static bool subghz_history_read_uint32(FlipperFormat* ff, const char* key, uint32_t* value) {
    flipper_format_rewind(ff);
    return flipper_format_read_uint32(ff, key, value, 1);
}

static bool
    subghz_history_protocol_shows_counter(const char* protocol_name, SubGhzProtocolType type) {
    if(!protocol_name) return false;
    if(type == SubGhzProtocolTypeStatic) return false;
    if(!strcmp(protocol_name, "Hollarm") || !strcmp(protocol_name, "Nord ICE") ||
       !strcmp(protocol_name, "Dooya")) {
        return false;
    }
    if(!strcmp(protocol_name, "Fiat V0") || !strcmp(protocol_name, "KL Unknown")) {
        return false;
    }
    return true;
}

static void subghz_history_format_item_string(
    FlipperFormat* ff,
    FuriString* output,
    SubGhzProtocolType type) {
    FuriString* protocol = furi_string_alloc();
    FuriString* manufacture = furi_string_alloc();
    uint32_t counter = 0;
    bool have_counter = false;

    do {
        if(!subghz_history_read_string(ff, "Protocol", protocol)) {
            furi_string_set(output, "?");
            break;
        }

        if(!strcmp(furi_string_get_cstr(protocol), "KeeLoq") &&
           subghz_history_read_string(ff, "Manufacture", manufacture)) {
            uint32_t te = 0;
            const bool half_rate = subghz_history_read_uint32(ff, "TE", &te) &&
                                   (te == KEELOQ_TE_FAST);
            furi_string_printf(
                protocol,
                half_rate ? "KL HR %s" : "KL %s",
                furi_string_get_cstr(manufacture));
        } else if(!strcmp(furi_string_get_cstr(protocol), "Kia V3/V4")) {
            uint32_t kia_version = 0;
            if(subghz_history_read_uint32(ff, "KIAVersion", &kia_version)) {
                furi_string_set(protocol, kia_version == 0 ? "Kia V4" : "Kia V3");
            }
        } else if(!strcmp(furi_string_get_cstr(protocol), "Urmet")) {
            uint32_t bit = 0;
            if(subghz_history_read_uint32(ff, "Bit", &bit)) {
                furi_string_printf(protocol, "Urmet %lubit", bit);
            }
        }

        if(subghz_history_protocol_shows_counter(furi_string_get_cstr(protocol), type)) {
            have_counter = subghz_history_read_uint32(ff, "Cnt", &counter);
            if(!have_counter) {
                have_counter = subghz_history_read_uint32(ff, "RawCnt", &counter);
            }
        }

        if(!strcmp(furi_string_get_cstr(protocol), "PSA")) {
            if(have_counter) {
                furi_string_printf(output, "PSA 80bit Cnt:%lX", counter);
            } else {
                furi_string_set(output, "PSA 80bit");
            }
        } else if(have_counter) {
            furi_string_printf(output, "%s - %lX", furi_string_get_cstr(protocol), counter);
        } else {
            furi_string_set(output, protocol);
        }
    } while(false);

    furi_string_free(manufacture);
    furi_string_free(protocol);
}

static SubGhzHistoryButtonIcon subghz_history_button_icon_from_action_text(const char* text) {
    if(!text) return SubGhzHistoryButtonIconDefault;
    if(strstr(text, "Unlock") || strstr(text, "Open")) {
        return SubGhzHistoryButtonIconUnlock;
    } else if(strstr(text, "Lock") || strstr(text, "Close")) {
        return SubGhzHistoryButtonIconLock;
    }

    return SubGhzHistoryButtonIconDefault;
}

static SubGhzHistoryButtonIcon subghz_history_button_icon_from_text(const char* text) {
    const char* button_text = strstr(text, "Btn");
    if(button_text) {
        SubGhzHistoryButtonIcon icon = subghz_history_button_icon_from_action_text(button_text);
        if(icon != SubGhzHistoryButtonIconDefault) return icon;
    }

    return subghz_history_button_icon_from_action_text(text);
}

static SubGhzHistoryButtonIcon
    subghz_history_button_icon_from_lock_unlock(bool lock, bool unlock) {
    if(unlock) return SubGhzHistoryButtonIconUnlock;
    if(lock) return SubGhzHistoryButtonIconLock;
    return SubGhzHistoryButtonIconDefault;
}

static SubGhzHistoryButtonIcon subghz_history_button_icon_from_fields(FlipperFormat* ff) {
    FuriString* protocol = furi_string_alloc();
    FuriString* display = furi_string_alloc();
    uint32_t btn = 0;
    uint32_t type = 0;
    bool have_type = false;
    SubGhzHistoryButtonIcon icon = SubGhzHistoryButtonIconDefault;

    do {
        if(subghz_history_read_string(ff, "Disp", display)) {
            icon = subghz_history_button_icon_from_text(furi_string_get_cstr(display));
            if(icon != SubGhzHistoryButtonIconDefault) break;
        }

        if(!subghz_history_read_string(ff, "Protocol", protocol)) break;
        if(!subghz_history_read_uint32(ff, "Btn", &btn)) break;

        have_type = subghz_history_read_uint32(ff, "Type", &type);
        const char* protocol_name = furi_string_get_cstr(protocol);
        const uint8_t low_nibble = btn & 0x0FU;

        if(strstr(protocol_name, "Chrysler")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x01U, btn == 0x02U);
        } else if(!strcmp(protocol_name, "Fiat V0")) {
            icon = subghz_history_button_icon_from_lock_unlock(
                low_nibble >= 0x04U && low_nibble <= 0x07U,
                low_nibble >= 0x08U && low_nibble <= 0x0BU);
        } else if(!strcmp(protocol_name, "Fiat V1")) {
            icon = subghz_history_button_icon_from_lock_unlock(
                btn == 0x04U || btn == 0x01U, btn == 0x08U);
        } else if(!strcmp(protocol_name, "Fiat V2")) {
            const uint8_t button = btn >> 6U;
            icon = subghz_history_button_icon_from_lock_unlock(button == 0x02U, button == 0x03U);
        } else if(!strcmp(protocol_name, "Ford V0")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x02U, btn == 0x04U);
        } else if(!strcmp(protocol_name, "Ford V1") || !strcmp(protocol_name, "Ford V3")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x01U, btn == 0x02U);
        } else if(!strcmp(protocol_name, "Ford V2")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x10U, btn == 0x11U);
        } else if(!strcmp(protocol_name, "Honda Static")) {
            icon = subghz_history_button_icon_from_lock_unlock(
                btn == 0x01U || btn == 0x09U, btn == 0x02U);
        } else if(!strcmp(protocol_name, "Honda V1")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x08U, btn == 0x00U);
        } else if(!strcmp(protocol_name, "Honda V2")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x02U, btn == 0x04U);
        } else if(strstr(protocol_name, "Kia")) {
            if(!strcmp(protocol_name, "Kia V0") && have_type && type == 2U) {
                icon = subghz_history_button_icon_from_lock_unlock(btn == 0x03U, btn == 0x04U);
            } else {
                icon = subghz_history_button_icon_from_lock_unlock(btn == 0x01U, btn == 0x02U);
            }
        } else if(!strcmp(protocol_name, "Mazda V0")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x01U, btn == 0x02U);
        } else if(!strcmp(protocol_name, "Mazda V2")) {
            const uint8_t mazda_v2_btn = (uint8_t)(btn & 0x7FU);
            icon = subghz_history_button_icon_from_lock_unlock(
                mazda_v2_btn == 0x04U || mazda_v2_btn == 0x06U,
                mazda_v2_btn == 0x08U || mazda_v2_btn == 0x0AU);
        } else if(!strcmp(protocol_name, "Opel V1")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x04U, btn == 0x08U);
        } else if(!strcmp(protocol_name, "PSA")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x04U, btn == 0x01U);
        } else if(!strcmp(protocol_name, "Renault V0")) {
            icon = subghz_history_button_icon_from_lock_unlock(
                btn == 0x06U || (low_nibble >= 0x04U && low_nibble <= 0x07U),
                btn == 0x0AU || (low_nibble >= 0x08U && low_nibble <= 0x0BU));
        } else if(!strcmp(protocol_name, "Renault V1")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x01U, btn == 0x02U);
        } else if(!strcmp(protocol_name, "Mercedes V1")) {
            icon = subghz_history_button_icon_from_lock_unlock(btn == 0x00U, btn == 0x01U);
        } else if(!strcmp(protocol_name, "Subaru")) {
            icon = subghz_history_button_icon_from_lock_unlock(
                (btn & 0x03U) == 0x00U, (btn & 0x03U) == 0x01U);
        } else if(!strcmp(protocol_name, "VAG")) {
            icon = subghz_history_button_icon_from_lock_unlock(
                btn == 0x02U || btn == 0x20U, btn == 0x01U || btn == 0x10U);
        }
    } while(false);

    furi_string_free(display);
    furi_string_free(protocol);
    return icon;
}

static SubGhzRadioPreset*
    subghz_history_preset_acquire(SubGhzHistory* instance, const SubGhzRadioPreset* preset) {
    for(size_t item_index = 0; item_index < SubGhzHistoryItemArray_size(instance->history->data);
        item_index++) {
        SubGhzHistoryItem* item = SubGhzHistoryItemArray_get(instance->history->data, item_index);
        const SubGhzRadioPreset* stored = item->preset;
        if(stored->frequency == preset->frequency && stored->data_size == preset->data_size &&
           furi_string_equal(stored->name, preset->name) &&
           ((!stored->data && !preset->data) ||
            (stored->data && preset->data &&
             !memcmp(stored->data, preset->data, preset->data_size)))) {
            ((SubGhzHistoryPreset*)item->preset)->references++;
            return item->preset;
        }
    }
    return subghz_history_preset_copy(preset);
}

bool subghz_history_add_to_history(
    SubGhzHistory* instance,
    void* context,
    SubGhzRadioPreset* preset,
    uint32_t air_time) {
    return subghz_history_add_to_history_source(instance, context, preset, 0, air_time);
}

static bool subghz_history_decimal_field(
    const uint8_t* line,
    size_t size,
    const char* field,
    size_t field_size) {
    if(size <= field_size || memcmp(line, field, field_size)) return false;
    for(size_t i = field_size; i < size; ++i) {
        if(line[i] < '0' || line[i] > '9') return false;
    }
    return true;
}

static bool subghz_history_same_payload(
    const SubGhzProtocol* protocol,
    const uint8_t* saved,
    size_t saved_size,
    const uint8_t* received,
    size_t received_size) {
    if(saved_size == received_size && !memcmp(saved, received, saved_size)) return true;
    const bool princeton = protocol == &subghz_protocol_princeton;
    const bool kia = protocol == &subghz_protocol_kia_v3_v4;
    if(!princeton && !kia) return false;

    while(saved_size && received_size) {
        const uint8_t* saved_end = memchr(saved, '\n', saved_size);
        const uint8_t* received_end = memchr(received, '\n', received_size);
        if(!saved_end || !received_end) return false;
        const size_t saved_len = saved_end - saved;
        const size_t received_len = received_end - received;
        if(saved_len != received_len || memcmp(saved, received, saved_len)) {
            const char* field = "CRC: ";
            if(princeton) {
                field = saved_len >= 4 && !memcmp(saved, "TE: ", 4) ? "TE: " : "Guard_time: ";
            }
            const size_t size = strlen(field);
            if(!subghz_history_decimal_field(saved, saved_len, field, size) ||
               !subghz_history_decimal_field(received, received_len, field, size))
                return false;
        }
        saved = saved_end + 1;
        received = received_end + 1;
        saved_size -= saved_len + 1;
        received_size -= received_len + 1;
    }
    return !saved_size && !received_size;
}

static bool subghz_history_same_frame(SubGhzHistoryItem* item, Stream* received) {
    if(!item->serialized || !item->received_size) return false;
    const uint8_t* bytes = string_stream_data(received);
    const size_t received_size = stream_size(received);
    size_t offset = 0;
    if(item->header_stripped) {
        const SubGhzHistoryPreset* shared = (SubGhzHistoryPreset*)item->preset;
        offset = shared->header_size;
        if(!shared->header || received_size <= offset || memcmp(bytes, shared->header, offset))
            return false;
    }

    const size_t size = item->received_size - offset;
    return size <= item->serialized_size &&
           subghz_history_same_payload(
               item->protocol, item->serialized, size, bytes + offset, received_size - offset);
}

static bool subghz_history_add_to_history_source_locked(
    SubGhzHistory* instance,
    void* context,
    SubGhzRadioPreset* preset,
    uint8_t source,
    uint32_t air_time) {
    furi_assert(instance);
    furi_assert(context);

    if(memmgr_get_free_heap() < SUBGHZ_HISTORY_FREE_HEAP ||
       memmgr_heap_get_max_free_block() < SUBGHZ_HISTORY_FREE_BLOCK)
        return false;
    if(instance->last_index_write >= SUBGHZ_HISTORY_MAX) return false;

    SubGhzProtocolDecoderBase* decoder_base = context;
    source = source ? 1 : 0;
    const uint8_t hash = subghz_protocol_decoder_base_get_hash_data(decoder_base);
    SubGhzHistoryItem* previous = NULL;
    if(instance->last_index_write && instance->last_hash_set[source] &&
       instance->last_hash[source] == hash &&
       (uint32_t)(air_time - instance->last_air_time[source]) < 500) {
        SubGhzHistoryItem* item =
            SubGhzHistoryItemArray_get(instance->history->data, instance->last_index_write - 1U);
        if(item->source == source && item->protocol == decoder_base->protocol) previous = item;
    }

    if(!instance->receive_format) instance->receive_format = flipper_format_string_alloc();
    FlipperFormat* flipper_string = instance->receive_format;
    Stream* stream = flipper_format_get_raw_stream(flipper_string);
    if(!previous) {
        furi_string_reset(instance->tmp_string);
        subghz_protocol_decoder_base_get_string(decoder_base, instance->tmp_string);
    }
    if(subghz_protocol_decoder_base_serialize(decoder_base, flipper_string, preset) !=
       SubGhzProtocolStatusOk) {
        stream_clean(stream);
        return false;
    }
    if(previous && subghz_history_same_frame(previous, stream)) {
        instance->last_air_time[source] = air_time;
        stream_clean(stream);
        return false;
    }
    if(previous) {
        furi_string_reset(instance->tmp_string);
        subghz_protocol_decoder_base_get_string(decoder_base, instance->tmp_string);
    }

    instance->last_hash[source] = hash;
    instance->last_hash_set[source] = true;
    instance->last_air_time[source] = air_time;

    SubGhzRadioPreset* snapshot = subghz_history_preset_acquire(instance, preset);
    SubGhzHistoryItem* item = SubGhzHistoryItemArray_push_raw(instance->history->data);
    item->preset = snapshot;
    item->type = decoder_base->protocol->type;
    item->protocol = decoder_base->protocol;
    item->source = source;
    furi_hal_rtc_get_datetime(&item->datetime);

    item->flipper_string = flipper_string;
    item->serialized = NULL;
    item->serialized_size = 0;
    item->received_size = stream_size(stream);
    item->header_stripped = false;
    furi_string_reset(instance->item_fmt);
    subghz_history_format_item_string(item->flipper_string, instance->item_fmt, item->type);
    item->button_icon =
        subghz_history_button_icon_from_text(furi_string_get_cstr(instance->tmp_string));
    if(item->button_icon == SubGhzHistoryButtonIconDefault) {
        item->button_icon = subghz_history_button_icon_from_fields(item->flipper_string);
    }

    // Geotag the item so that saving it writes the coordinates into the .sub file.
    // Appended last, after the duplicate check and item-string formatting above.
    if(instance->gps_valid) {
        stream_seek(stream, 0, StreamOffsetFromEnd);
        flipper_format_write_float(item->flipper_string, "Lat", &instance->gps_latitude, 1);
        flipper_format_write_float(item->flipper_string, "Lon", &instance->gps_longitude, 1);
    }

    if(subghz_history_item_pack(item, stream)) {
        stream_clean(stream);
        item->flipper_string = NULL;
    } else {
        flipper_format_rewind(item->flipper_string);
        instance->receive_format = NULL;
    }
    item->label = subghz_history_label_alloc(instance->item_fmt);
    if(decoder_base->protocol->flag & SubGhzProtocolFlag_Send)
        subghz_history_reserve_locked(
            instance, subghz_history_tx_budget_for(decoder_base->protocol->name, true));

    instance->last_index_write++;
    return true;
}

bool subghz_history_add_to_history_source(
    SubGhzHistory* instance,
    void* context,
    SubGhzRadioPreset* preset,
    uint8_t source,
    uint32_t air_time) {
    furi_assert(instance);
    furi_mutex_acquire(instance->format_mutex, FuriWaitForever);
    const bool added =
        subghz_history_add_to_history_source_locked(
            instance, context, preset, source, air_time);
    furi_mutex_release(instance->format_mutex);
    return added;
}
