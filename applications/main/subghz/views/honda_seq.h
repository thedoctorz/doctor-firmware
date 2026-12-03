/**
 * @file honda_seq.h
 * GUI: Honda Rollback sequence press-picker view.
 *
 * A small scrollable list of candidate presses, each shown with a lock/unlock
 * icon and its counter, plus a footer that shows the already-picked sequence as
 * icons. The scene builds the rows; the view is otherwise self-contained and
 * emits, on OK, the per-row custom event the scene asked it to carry.
 */
#pragma once

#include <gui/view.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SubGhzViewHondaSeq SubGhzViewHondaSeq;

typedef void (*SubGhzViewHondaSeqCallback)(void* context, uint32_t event);

typedef enum {
    SubGhzHondaSeqIconLock = 0,
    SubGhzHondaSeqIconUnlock = 1,
    SubGhzHondaSeqIconOther = 2,
} SubGhzHondaSeqIcon;

SubGhzViewHondaSeq* subghz_view_honda_seq_alloc(void);

void subghz_view_honda_seq_free(SubGhzViewHondaSeq* instance);

View* subghz_view_honda_seq_get_view(SubGhzViewHondaSeq* instance);

void subghz_view_honda_seq_set_callback(
    SubGhzViewHondaSeq* instance,
    SubGhzViewHondaSeqCallback callback,
    void* context);

void subghz_view_honda_seq_reset(SubGhzViewHondaSeq* instance);

void subghz_view_honda_seq_set_review(SubGhzViewHondaSeq* instance, uint8_t count, uint32_t event);

void subghz_view_honda_seq_add_row(
    SubGhzViewHondaSeq* instance,
    SubGhzHondaSeqIcon icon,
    uint16_t counter,
    uint32_t event);

void subghz_view_honda_seq_set_picked(
    SubGhzViewHondaSeq* instance,
    const uint8_t* icons,
    uint8_t n);

void subghz_view_honda_seq_set_empty_hint(SubGhzViewHondaSeq* instance, const char* hint);

void subghz_view_honda_seq_set_status(SubGhzViewHondaSeq* instance, const char* status);

void subghz_view_honda_seq_commit(SubGhzViewHondaSeq* instance, uint8_t selected);

#ifdef __cplusplus
}
#endif
