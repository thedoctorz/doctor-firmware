#include "raw_i.h"
#include <lib/flipper_format/flipper_format.h>
#include "../subghz_file_encoder_worker_i.h"

#include "../blocks/const.h"
#include "../blocks/generic.h"

#include <flipper_format/flipper_format_i.h>
#include <lib/toolbox/stream/stream.h>
#include <lib/toolbox/path.h>
#include <inttypes.h>
#include <storage/storage.h>

#define TAG "SubGhzProtocolRaw"

#define SUBGHZ_DOWNLOAD_MAX_SIZE 512

static const SubGhzBlockConst subghz_protocol_raw_const = {
    .te_short = 20,
    .te_long = 32700,
    .te_delta = 0,
    .min_count_bit_for_found = 0,
};

struct SubGhzProtocolDecoderRAW {
    SubGhzProtocolDecoderBase base;

    int32_t* upload_raw;
    uint16_t ind_write;
    Storage* storage;
    FlipperFormat* flipper_file;
    uint32_t file_is_open;
    FuriString* file_name;
    size_t sample_write;
    bool last_level;
    bool pause;
    volatile bool write_failed;
    bool capture_gap;
    FuriString* line;
};

struct SubGhzProtocolEncoderRAW {
    SubGhzProtocolEncoderBase base;

    bool is_running;
    bool loop;
    FuriString* file_name;
    FuriString* radio_device_name;
    SubGhzFileEncoderWorker* file_worker_encoder;
};

typedef enum {
    RAWFileIsOpenClose = 0,
    RAWFileIsOpenWrite,
    RAWFileIsOpenRead,
} RAWFilIsOpen;

const SubGhzProtocolDecoder subghz_protocol_raw_decoder = {
    .alloc = subghz_protocol_decoder_raw_alloc,
    .free = subghz_protocol_decoder_raw_free,

    .feed = subghz_protocol_decoder_raw_feed,
    .reset = subghz_protocol_decoder_raw_reset,

    .get_hash_data = NULL,
    .serialize = NULL,
    .deserialize = subghz_protocol_decoder_raw_deserialize,
    .get_string = subghz_protocol_decoder_raw_get_string,
};

const SubGhzProtocolEncoder subghz_protocol_raw_encoder = {
    .alloc = subghz_protocol_encoder_raw_alloc,
    .free = subghz_protocol_encoder_raw_free,

    .deserialize = subghz_protocol_encoder_raw_deserialize,
    .stop = subghz_protocol_encoder_raw_stop,
    .yield = subghz_protocol_encoder_raw_yield,
};

const SubGhzProtocol subghz_protocol_raw = {
    .name = SUBGHZ_PROTOCOL_RAW_NAME,
    .type = SubGhzProtocolTypeRAW,
    .flag = SubGhzProtocolFlag_433 | SubGhzProtocolFlag_868 | SubGhzProtocolFlag_315 |
            SubGhzProtocolFlag_AM | SubGhzProtocolFlag_FM | SubGhzProtocolFlag_RAW |
            SubGhzProtocolFlag_Load | SubGhzProtocolFlag_Save | SubGhzProtocolFlag_Send,

    .decoder = &subghz_protocol_raw_decoder,
    .encoder = &subghz_protocol_raw_encoder,
};

static bool
    subghz_protocol_raw_write_file_header(FlipperFormat* flipper_file, SubGhzRadioPreset* preset) {
    furi_assert(flipper_file);
    furi_assert(preset);

    FuriString* temp_str = furi_string_alloc();
    bool result = false;

    do {
        if(!flipper_format_write_header_cstr(
               flipper_file, SUBGHZ_RAW_FILE_TYPE, SUBGHZ_RAW_FILE_VERSION)) {
            FURI_LOG_E(TAG, "Unable to add header");
            break;
        }

        if(!flipper_format_write_uint32(flipper_file, "Frequency", &preset->frequency, 1)) {
            FURI_LOG_E(TAG, "Unable to add Frequency");
            break;
        }

        subghz_block_generic_get_preset_name(furi_string_get_cstr(preset->name), temp_str);
        if(!flipper_format_write_string_cstr(
               flipper_file, "Preset", furi_string_get_cstr(temp_str))) {
            FURI_LOG_E(TAG, "Unable to add Preset");
            break;
        }
        if(!strcmp(furi_string_get_cstr(temp_str), "FuriHalSubGhzPresetCustom")) {
            if(!flipper_format_write_string_cstr(flipper_file, "Custom_preset_module", "CC1101")) {
                FURI_LOG_E(TAG, "Unable to add Custom_preset_module");
                break;
            }
            if(!flipper_format_write_hex(
                   flipper_file, "Custom_preset_data", preset->data, preset->data_size)) {
                FURI_LOG_E(TAG, "Unable to add Custom_preset_data");
                break;
            }
        }
        if(!flipper_format_write_string_cstr(flipper_file, "Protocol", SUBGHZ_PROTOCOL_RAW_NAME)) {
            FURI_LOG_E(TAG, "Unable to add Protocol");
            break;
        }

        result = true;
    } while(false);

    furi_string_free(temp_str);
    return result;
}

static int32_t subghz_protocol_raw_level_duration_to_raw(const LevelDuration* level_duration) {
    if(level_duration_get_level(*level_duration)) {
        return (int32_t)level_duration_get_duration(*level_duration);
    }
    return -(int32_t)level_duration_get_duration(*level_duration);
}

bool subghz_protocol_raw_save_upload_to_file(
    const LevelDuration* upload,
    size_t upload_size,
    SubGhzRadioPreset* preset,
    const char* file_path) {
    furi_check(upload);
    furi_check(preset);
    furi_check(file_path);

    if(upload_size == 0 || level_duration_is_wait(upload[0])) {
        return false;
    }

    Storage* storage = furi_record_open(RECORD_STORAGE);
    FlipperFormat* flipper_file = flipper_format_file_alloc(storage);
    int32_t* raw_data = malloc(SUBGHZ_DOWNLOAD_MAX_SIZE * sizeof(int32_t));
    bool saved = false;

    do {
        FuriString* dir_name = furi_string_alloc();
        path_extract_dirname(file_path, dir_name);
        if(!storage_simply_mkdir(storage, furi_string_get_cstr(dir_name))) {
            furi_string_free(dir_name);
            break;
        }
        furi_string_free(dir_name);

        if(!storage_simply_remove(storage, file_path)) {
            break;
        }

        if(!flipper_format_file_open_always(flipper_file, file_path)) {
            FURI_LOG_E(TAG, "Unable to open file for write: %s", file_path);
            break;
        }

        if(!subghz_protocol_raw_write_file_header(flipper_file, preset)) {
            break;
        }

        size_t index = 0;
        while(index < upload_size) {
            size_t chunk_size = upload_size - index;
            if(chunk_size > SUBGHZ_DOWNLOAD_MAX_SIZE) {
                chunk_size = SUBGHZ_DOWNLOAD_MAX_SIZE;
            }

            for(size_t i = 0; i < chunk_size; i++) {
                raw_data[i] = subghz_protocol_raw_level_duration_to_raw(&upload[index + i]);
            }

            if(!flipper_format_write_int32(flipper_file, "RAW_Data", raw_data, chunk_size)) {
                FURI_LOG_E(TAG, "Unable to add RAW_Data");
                break;
            }

            index += chunk_size;
        }

        if(index < upload_size) {
            break;
        }

        flipper_format_file_close(flipper_file);
        saved = (storage_common_stat(storage, file_path, NULL) == FSE_OK);
    } while(false);

    if(!saved && flipper_file) {
        flipper_format_file_close(flipper_file);
    }

    free(raw_data);
    flipper_format_free(flipper_file);
    furi_record_close(RECORD_STORAGE);

    return saved;
}

bool subghz_protocol_raw_save_to_file_init(
    SubGhzProtocolDecoderRAW* instance,
    const char* dev_name,
    SubGhzRadioPreset* preset) {
    furi_check(instance);

    instance->storage = furi_record_open(RECORD_STORAGE);
    instance->flipper_file = flipper_format_file_alloc(instance->storage);

    FuriString* temp_str;
    temp_str = furi_string_alloc();
    bool init = false;

    do {
        // Create subghz folder directory if necessary
        if(!storage_simply_mkdir(instance->storage, SUBGHZ_RAW_FOLDER)) {
            break;
        }

        furi_string_set(instance->file_name, dev_name);
        // First remove subghz device file if it was saved
        furi_string_printf(
            temp_str, "%s/%s%s", SUBGHZ_RAW_FOLDER, dev_name, SUBGHZ_APP_FILENAME_EXTENSION);

        if(!storage_simply_remove(instance->storage, furi_string_get_cstr(temp_str))) {
            break;
        }

        // Open file
        if(!flipper_format_file_open_always(
               instance->flipper_file, furi_string_get_cstr(temp_str))) {
            FURI_LOG_E(TAG, "Unable to open file for write: %s", furi_string_get_cstr(temp_str));
            break;
        }

        if(!subghz_protocol_raw_write_file_header(instance->flipper_file, preset)) {
            break;
        }

        instance->upload_raw = malloc(SUBGHZ_DOWNLOAD_MAX_SIZE * sizeof(int32_t));
        if(!instance->line) instance->line = furi_string_alloc();
        furi_string_reserve(instance->line, SUBGHZ_DOWNLOAD_MAX_SIZE * 7 + 16);
        instance->file_is_open = RAWFileIsOpenWrite;
        instance->ind_write = 0;
        instance->sample_write = 0;
        instance->last_level = false;
        instance->pause = false;
        instance->write_failed = false;
        instance->capture_gap = false;
        init = true;
    } while(0);

    if(!init) {
        flipper_format_free(instance->flipper_file);
        furi_record_close(RECORD_STORAGE);
    }
    furi_string_free(temp_str);

    return init;
}

static bool subghz_protocol_raw_save_to_file_write(SubGhzProtocolDecoderRAW* instance) {
    furi_assert(instance);

    bool is_write = false;
    if(instance->file_is_open == RAWFileIsOpenWrite) {
        FuriString* line = instance->line;
        furi_string_set_str(line, "RAW_Data: ");
        for(uint16_t i = 0; i < instance->ind_write; i++) {
            furi_string_cat_printf(
                line,
                (i + 1u < instance->ind_write) ? "%" PRIi32 " " : "%" PRIi32,
                instance->upload_raw[i]);
        }
        furi_string_push_back(line, '\n');
        Stream* stream = flipper_format_get_raw_stream(instance->flipper_file);
        if(stream_write_string(stream, line) != furi_string_size(line)) {
            instance->write_failed = true;
            FURI_LOG_E(TAG, "Unable to add RAW_Data");
        } else {
            instance->sample_write += instance->ind_write;
            instance->ind_write = 0;
            is_write = true;
        }
    }
    return is_write;
}

bool subghz_protocol_raw_recording_finish(SubGhzProtocolDecoderRAW* instance) {
    furi_check(instance);
    if(instance->file_is_open == RAWFileIsOpenClose) return true;

    if(instance->file_is_open == RAWFileIsOpenWrite && !instance->write_failed &&
       instance->ind_write)
        subghz_protocol_raw_save_to_file_write(instance);
    free(instance->upload_raw);
    instance->upload_raw = NULL;
    if(instance->line) {
        furi_string_free(instance->line);
        instance->line = NULL;
    }
    if(!flipper_format_file_close(instance->flipper_file)) instance->write_failed = true;
    flipper_format_free(instance->flipper_file);
    furi_record_close(RECORD_STORAGE);
    instance->file_is_open = RAWFileIsOpenClose;
    instance->ind_write = 0;
    return !instance->write_failed;
}

void subghz_protocol_raw_save_to_file_stop(SubGhzProtocolDecoderRAW* instance) {
    subghz_protocol_raw_recording_finish(instance);
}

bool subghz_protocol_raw_recording_failed(const SubGhzProtocolDecoderRAW* instance) {
    return instance->write_failed;
}

bool subghz_protocol_raw_recording_has_gap(const SubGhzProtocolDecoderRAW* instance) {
    return instance->file_is_open == RAWFileIsOpenWrite && instance->capture_gap;
}

void subghz_protocol_raw_recording_mark_gap(SubGhzProtocolDecoderRAW* instance) {
    if(instance->file_is_open == RAWFileIsOpenWrite) instance->capture_gap = true;
}

void subghz_protocol_raw_save_to_file_pause(SubGhzProtocolDecoderRAW* instance, bool pause) {
    furi_check(instance);

    if(instance->pause != pause) {
        instance->pause = pause;
    }
}

size_t subghz_protocol_raw_get_sample_write(SubGhzProtocolDecoderRAW* instance) {
    furi_check(instance);
    return instance->sample_write + (instance->write_failed ? 0 : instance->ind_write);
}

void* subghz_protocol_decoder_raw_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolDecoderRAW* instance = malloc(sizeof(SubGhzProtocolDecoderRAW));
    instance->base.protocol = &subghz_protocol_raw;
    instance->upload_raw = NULL;
    instance->ind_write = 0;
    instance->last_level = false;
    instance->file_is_open = RAWFileIsOpenClose;
    instance->file_name = furi_string_alloc();
    instance->line = NULL;

    return instance;
}

void subghz_protocol_decoder_raw_free(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderRAW* instance = context;
    furi_string_free(instance->file_name);
    subghz_protocol_raw_save_to_file_stop(instance);
    free(instance);
}

void subghz_protocol_decoder_raw_reset(void* context) {
    furi_check(context);
    SubGhzProtocolDecoderRAW* instance = context;
    if(instance->file_is_open == RAWFileIsOpenWrite) return;

    instance->ind_write = 0;
    instance->last_level = false;
}

void subghz_protocol_decoder_raw_feed(void* context, bool level, uint32_t duration) {
    furi_check(context);
    SubGhzProtocolDecoderRAW* instance = context;
    // Add check if we got duration higher than 1 second, we skipping it, temp fix
    if(!instance->write_failed && !instance->pause && instance->upload_raw &&
       duration < 1000000U) {
        if(duration > subghz_protocol_raw_const.te_short) {
            if(instance->last_level != level) {
                instance->last_level = (level ? true : false);
                instance->upload_raw[instance->ind_write++] = (level ? duration : -duration);
            }
        }

        if(instance->ind_write == SUBGHZ_DOWNLOAD_MAX_SIZE) {
            subghz_protocol_raw_save_to_file_write(instance);
        }
    }
}

SubGhzProtocolStatus
    subghz_protocol_decoder_raw_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    UNUSED(context);
    UNUSED(flipper_format);
    // stub, for backwards compatibility
    return SubGhzProtocolStatusOk;
}

void subghz_protocol_decoder_raw_get_string(void* context, FuriString* output) {
    furi_check(context);
    //SubGhzProtocolDecoderRAW* instance = context;
    UNUSED(context);
    furi_string_cat_printf(output, "RAW Data");
}

void* subghz_protocol_encoder_raw_alloc(SubGhzEnvironment* environment) {
    UNUSED(environment);
    SubGhzProtocolEncoderRAW* instance = malloc(sizeof(SubGhzProtocolEncoderRAW));

    instance->base.protocol = &subghz_protocol_raw;
    instance->file_name = furi_string_alloc();
    instance->radio_device_name = furi_string_alloc();
    instance->is_running = false;
    instance->loop = false;
    return instance;
}

void subghz_protocol_encoder_raw_stop(void* context) {
    furi_check(context);
    SubGhzProtocolEncoderRAW* instance = context;
    instance->is_running = false;
    if(instance->file_worker_encoder &&
       subghz_file_encoder_worker_is_running(instance->file_worker_encoder)) {
        subghz_file_encoder_worker_stop(instance->file_worker_encoder);
        subghz_file_encoder_worker_free(instance->file_worker_encoder);
        instance->file_worker_encoder = NULL;
    }
}

void subghz_protocol_encoder_raw_free(void* context) {
    furi_check(context);
    SubGhzProtocolEncoderRAW* instance = context;
    subghz_protocol_encoder_raw_stop(instance);
    furi_string_free(instance->file_name);
    furi_string_free(instance->radio_device_name);
    free(instance);
}

void subghz_protocol_raw_file_encoder_worker_set_callback_end(
    SubGhzProtocolEncoderRAW* instance,
    SubGhzProtocolEncoderRAWCallbackEnd callback_end,
    void* context_end) {
    furi_check(instance);
    furi_check(callback_end);
    subghz_file_encoder_worker_callback_end(
        instance->file_worker_encoder, callback_end, context_end);
}

static bool subghz_protocol_encoder_raw_worker_init(SubGhzProtocolEncoderRAW* instance) {
    furi_assert(instance);
    furi_check(!instance->file_worker_encoder);

    instance->file_worker_encoder = subghz_file_encoder_worker_alloc();
    subghz_file_encoder_worker_set_loop(instance->file_worker_encoder, instance->loop);
    if(subghz_file_encoder_worker_start(
           instance->file_worker_encoder,
           furi_string_get_cstr(instance->file_name),
           furi_string_get_cstr(instance->radio_device_name))) {
        //the worker needs a file in order to open and read part of the file
        furi_delay_ms(100);
        instance->is_running = true;
    } else {
        subghz_protocol_encoder_raw_stop(instance);
    }
    return instance->is_running;
}

void subghz_protocol_raw_gen_fff_data(
    FlipperFormat* flipper_format,
    const char* file_path,
    const char* radio_device_name) {
    furi_check(flipper_format);

    do {
        stream_clean(flipper_format_get_raw_stream(flipper_format));
        if(!flipper_format_write_string_cstr(flipper_format, "Protocol", "RAW")) {
            FURI_LOG_E(TAG, "Unable to add Protocol");
            break;
        }

        if(!flipper_format_write_string_cstr(flipper_format, "File_name", file_path)) {
            FURI_LOG_E(TAG, "Unable to add File_name");
            break;
        }

        if(!flipper_format_write_string_cstr(
               flipper_format, "Radio_device_name", radio_device_name)) {
            FURI_LOG_E(TAG, "Unable to add Radio_device_name");
            break;
        }
    } while(false);
}

SubGhzProtocolStatus
    subghz_protocol_encoder_raw_deserialize(void* context, FlipperFormat* flipper_format) {
    furi_check(context);
    SubGhzProtocolEncoderRAW* instance = context;
    SubGhzProtocolStatus res = SubGhzProtocolStatusError;
    FuriString* temp_str;
    temp_str = furi_string_alloc();
    do {
        if(!flipper_format_rewind(flipper_format)) {
            FURI_LOG_E(TAG, "Rewind error");
            res = SubGhzProtocolStatusErrorParserOthers;
            break;
        }

        if(!flipper_format_read_string(flipper_format, "File_name", temp_str)) {
            FURI_LOG_E(TAG, "Missing File_name");
            res = SubGhzProtocolStatusErrorParserOthers;
            break;
        }
        furi_string_set(instance->file_name, temp_str);

        if(!flipper_format_read_string(flipper_format, "Radio_device_name", temp_str)) {
            FURI_LOG_E(TAG, "Missing Radio_device_name");
            res = SubGhzProtocolStatusErrorParserOthers;
            break;
        }
        furi_string_set(instance->radio_device_name, temp_str);

        uint32_t loop = 0;
        flipper_format_read_uint32(flipper_format, "Loop", &loop, 1);
        instance->loop = loop != 0;

        if(!subghz_protocol_encoder_raw_worker_init(instance)) {
            res = SubGhzProtocolStatusErrorEncoderGetUpload;
            break;
        }
        res = SubGhzProtocolStatusOk;
    } while(false);
    furi_string_free(temp_str);
    return res;
}

LevelDuration subghz_protocol_encoder_raw_yield(void* context) {
    furi_check(context);
    SubGhzProtocolEncoderRAW* instance = context;

    if(!instance->is_running) return level_duration_reset();
    return subghz_file_encoder_worker_get_level_duration(instance->file_worker_encoder);
}
