#include "../subghz_i.h"
#include "../helpers/subghz_txrx.h"

#include <lib/subghz/blocks/generic.h>
#include <lib/subghz/protocols/honda_rollback.h>

#include <flipper_format/flipper_format_i.h>
#include <toolbox/stream/stream.h>

#include <stdio.h>
#include <string.h>

enum {
    ReviewRow = 0x10000,
    ReviewSend = 0x20000
};

typedef enum {
    CommitOk,
    CommitSelectionChanged,
    CommitPrepareFailed,
} CommitStatus;

typedef struct {
    uint8_t serial[4];
    uint16_t counter;
    uint8_t command;
    uint32_t frequency;
} ReviewEntry;

typedef struct {
    uint8_t frame1[17];
    uint8_t frame2[17];
    uint32_t timing[20];
    uint32_t gaps[3];
} ReviewPress;

static bool read_u32(FlipperFormat* ff, const char* key, uint32_t* data, uint16_t size) {
    uint32_t count = 0;
    flipper_format_rewind(ff);
    if(!flipper_format_get_value_count(ff, key, &count) || count != size) return false;
    flipper_format_rewind(ff);
    return flipper_format_read_uint32(ff, key, data, size);
}

static bool read_entry(SubGhz* app, uint16_t row, ReviewEntry* entry, ReviewPress* press) {
    if(row >= subghz_history_get_item(app->history) ||
       strcmp(
           subghz_history_get_protocol_name(app->history, row),
           SUBGHZ_PROTOCOL_HONDA_ROLLBACK_NAME))
        return false;
    FlipperFormat* copy = subghz_history_get_raw_data_copy(app->history, row);
    if(!copy) return false;
    const SubGhzProtocolDecoder* parser = subghz_protocol_honda_rollback.decoder;
    SubGhzProtocolDecoderBase* decoder = parser->alloc(NULL);
    uint8_t frame[17];
    bool valid = parser->deserialize(decoder, copy) == SubGhzProtocolStatusOk &&
                 decoder->protocol == &subghz_protocol_honda_rollback &&
                 flipper_format_rewind(copy) &&
                 flipper_format_read_hex(copy, "Frame2", frame, sizeof(frame));
    if(valid && press) {
        memcpy(press->frame2, frame, sizeof(frame));
        flipper_format_rewind(copy);
        valid = flipper_format_read_hex(copy, "Frame1", press->frame1, sizeof(press->frame1)) &&
                read_u32(copy, "Timing", press->timing, 20) &&
                read_u32(copy, "Gaps", press->gaps, 3);
    }
    if(valid) {
        memcpy(entry->serial, frame + 4, sizeof(entry->serial));
        entry->command = frame[8];
        entry->counter = ((uint16_t)frame[10] << 8) | frame[11];
        entry->frequency = subghz_history_get_frequency(app->history, row);
    }
    parser->free(decoder);
    flipper_format_free(copy);
    return valid;
}

static bool follows(const ReviewEntry* previous, const ReviewEntry* next) {
    return previous->frequency == next->frequency &&
           !memcmp(previous->serial, next->serial, sizeof(next->serial)) &&
           next->counter == (uint16_t)(previous->counter + 1U);
}

static void honda_seq_callback(void* context, uint32_t event) {
    SubGhz* app = context;
    view_dispatcher_send_custom_event(app->view_dispatcher, event);
}

static SubGhzHondaSeqIcon command_icon(uint8_t command) {
    if(command == 0x21) return SubGhzHondaSeqIconLock;
    if(command == 0x22) return SubGhzHondaSeqIconUnlock;
    return SubGhzHondaSeqIconOther;
}

static void show_picker(SubGhz* app) {
    const unsigned count = app->honda_review.count;
    SubGhzViewHondaSeq* view = app->subghz_honda_seq;
    subghz_view_honda_seq_reset(view);

    if(count >= 2) subghz_view_honda_seq_set_review(view, (uint8_t)count, ReviewSend);

    uint8_t picked[5];
    for(unsigned i = 0; i < count; i++) {
        ReviewEntry picked_entry;
        picked[i] = read_entry(app, app->honda_review.rows[i], &picked_entry, NULL) ?
                        (uint8_t)command_icon(picked_entry.command) :
                        (uint8_t)SubGhzHondaSeqIconOther;
    }
    subghz_view_honda_seq_set_picked(view, picked, (uint8_t)count);

    bool found = false;
    ReviewEntry previous;
    const uint16_t start = count ? app->honda_review.rows[count - 1] + 1 : 0;
    const bool ready = !count || read_entry(app, start - 1, &previous, NULL);
    for(uint16_t i = start; ready && count < 5 && i < subghz_history_get_item(app->history); i++) {
        ReviewEntry entry;
        if(!read_entry(app, i, &entry, NULL) || (count && !follows(&previous, &entry))) continue;
        subghz_view_honda_seq_add_row(
            view, command_icon(entry.command), entry.counter, ReviewRow + i);
        found = true;
    }

    if(!found) {
        subghz_view_honda_seq_set_empty_hint(
            view, count ? "No next counter" : "No complete presses");
    }
    subghz_view_honda_seq_commit(view, count >= 2 ? 1u : 0u);
    view_dispatcher_switch_to_view(app->view_dispatcher, SubGhzViewIdHondaSeq);
}

static bool copy_history_to_tx(SubGhz* app, uint16_t row) {
    FlipperFormat* source = subghz_history_get_raw_data_copy(app->history, row);
    if(!source) return false;
    FlipperFormat* dest = subghz_txrx_get_fff_data(app->txrx);
    Stream* source_stream = flipper_format_get_raw_stream(source);
    Stream* dest_stream = flipper_format_get_raw_stream(dest);
    stream_clean(dest_stream);
    const size_t size = stream_size(source_stream);
    const bool copied = size && stream_copy_full(source_stream, dest_stream) == size;
    stream_rewind(dest_stream);
    flipper_format_free(source);
    return copied;
}

static void format_summary(SubGhz* app, const ReviewEntry* entries, unsigned count) {
    const uint32_t serial = ((uint32_t)entries[0].serial[0] << 24) |
                            ((uint32_t)entries[0].serial[1] << 16) |
                            ((uint32_t)entries[0].serial[2] << 8) | entries[0].serial[3];
    snprintf(
        app->honda_review.summary,
        sizeof(app->honda_review.summary),
        "Honda Rollback x%u\r\nSn:%08lX\r\nCnt:%04X-%04X\r\n",
        count,
        (unsigned long)serial,
        entries[0].counter,
        entries[count - 1].counter);
}

static CommitStatus commit_sequence(SubGhz* app) {
    const unsigned count = app->honda_review.count;
    if(count < 2 || count > 5) return CommitSelectionChanged;
    ReviewEntry* entries = malloc(sizeof(ReviewEntry) * count);
    ReviewPress* presses = malloc(sizeof(ReviewPress) * count);
    uint8_t* frame1 = malloc(17U * count);
    uint8_t* frame2 = malloc(17U * count);
    uint32_t* timing = malloc(20U * count * sizeof(uint32_t));
    uint32_t* gaps = malloc(3U * count * sizeof(uint32_t));
    CommitStatus status = (entries && presses && frame1 && frame2 && timing && gaps) ?
                              CommitOk :
                              CommitPrepareFailed;
    for(unsigned i = 0; status == CommitOk && i < count; i++) {
        if(!(read_entry(app, app->honda_review.rows[i], &entries[i], &presses[i]) &&
             (!i || follows(&entries[i - 1], &entries[i])))) {
            status = CommitSelectionChanged;
            break;
        }
        memcpy(frame1 + 17U * i, presses[i].frame1, 17);
        memcpy(frame2 + 17U * i, presses[i].frame2, 17);
        memcpy(timing + 20U * i, presses[i].timing, sizeof(presses[i].timing));
        memcpy(gaps + 3U * i, presses[i].gaps, sizeof(presses[i].gaps));
    }
    if(status == CommitOk && !copy_history_to_tx(app, app->honda_review.rows[0]))
        status = CommitPrepareFailed;
    if(status == CommitOk) {
        const uint32_t seq_count = count;
        FlipperFormat* dest = subghz_txrx_get_fff_data(app->txrx);
        if(!(flipper_format_insert_or_update_uint32(dest, "Seq_Count", &seq_count, 1) &&
             flipper_format_insert_or_update_hex(
                 dest, "Seq_Frame1", frame1, (uint16_t)(17U * count)) &&
             flipper_format_insert_or_update_hex(
                 dest, "Seq_Frame2", frame2, (uint16_t)(17U * count)) &&
             flipper_format_insert_or_update_uint32(
                 dest, "Seq_Timing", timing, (uint16_t)(20U * count)) &&
             flipper_format_insert_or_update_uint32(
                 dest, "Seq_Gaps", gaps, (uint16_t)(3U * count))))
            status = CommitPrepareFailed;
    }
    if(status == CommitOk) {
        SubGhzRadioPreset* preset =
            subghz_history_get_radio_preset(app->history, app->honda_review.rows[0]);
        subghz_txrx_set_tx_power(preset->data, preset->data_size, app->tx_power);
        subghz_txrx_set_preset(
            app->txrx,
            furi_string_get_cstr(preset->name),
            preset->frequency,
            preset->data,
            preset->data_size);
        format_summary(app, entries, count);
        for(unsigned i = 0; i < count; i++)
            app->honda_review.commands[i] = entries[i].command;
        app->honda_review.command_count = (uint8_t)count;
    }
    free(entries);
    free(presses);
    free(frame1);
    free(frame2);
    free(timing);
    free(gaps);
    return status;
}

void subghz_scene_honda_review_on_enter(void* context) {
    SubGhz* app = context;
    subghz_ensure_honda_seq(app);
    const bool keep = scene_manager_get_scene_state(app->scene_manager, SubGhzSceneHondaReview) !=
                      0;
    scene_manager_set_scene_state(app->scene_manager, SubGhzSceneHondaReview, 0);
    if(!keep) {
        app->honda_review.count = 0;
        app->honda_review.sequence = false;
        app->honda_review.summary[0] = '\0';
        app->honda_review.command_count = 0;
    }
    subghz_view_honda_seq_set_callback(app->subghz_honda_seq, honda_seq_callback, app);
    show_picker(app);
}

bool subghz_scene_honda_review_on_event(void* context, SceneManagerEvent event) {
    SubGhz* app = context;
    const unsigned count = app->honda_review.count;
    if(event.type == SceneManagerEventTypeBack && count) {
        app->honda_review.count--;
        show_picker(app);
        return true;
    }
    if(event.type != SceneManagerEventTypeCustom) return false;
    if(event.event >= ReviewRow && event.event < ReviewSend && count < 5) {
        const uint16_t row = event.event - ReviewRow;
        ReviewEntry entry, previous;
        if(read_entry(app, row, &entry, NULL) &&
           (!count || (row > app->honda_review.rows[count - 1] &&
                       read_entry(app, app->honda_review.rows[count - 1], &previous, NULL) &&
                       follows(&previous, &entry)))) {
            app->honda_review.rows[app->honda_review.count++] = row;
        }
        show_picker(app);
        return true;
    }
    if(event.event != ReviewSend || count < 2) return false;
    const CommitStatus status = commit_sequence(app);
    if(status != CommitOk) {
        subghz_view_honda_seq_set_status(
            app->subghz_honda_seq,
            status == CommitSelectionChanged ? "Changed, re-pick" : "TX prep failed");
        return true;
    }
    app->honda_review.sequence = true;
    app->state_notifications = SubGhzNotificationStateIDLE;
    subghz_block_generic_global.endless_tx = false;
    subghz_txrx_hopper_set_state(app->txrx, SubGhzHopperStateOFF);
    subghz_txrx_stop(app->txrx);
    scene_manager_set_scene_state(app->scene_manager, SubGhzSceneHondaReview, 1);
    scene_manager_next_scene(app->scene_manager, SubGhzSceneTransmitter);
    return true;
}

void subghz_scene_honda_review_on_exit(void* context) {
    SubGhz* app = context;
    subghz_view_honda_seq_reset(app->subghz_honda_seq);
    widget_reset(app->widget);
}
