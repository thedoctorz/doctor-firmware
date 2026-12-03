#include "honda_seq.h"

#include <assets_icons.h>
#include <input/input.h>
#include <gui/elements.h>

#include <stdio.h>
#include <string.h>

#define HONDA_SEQ_MAX_ROWS 64u
#define HONDA_SEQ_LIST_TOP 13u
#define HONDA_SEQ_FRAME_H  12u
#define HONDA_SEQ_VISIBLE  3u

typedef enum {
    HondaSeqRowCandidate = 0,
    HondaSeqRowReview = 1,
} HondaSeqRowKind;

typedef struct {
    uint8_t kind;
    uint8_t icon;
    uint16_t value;
    uint32_t event;
} HondaSeqRow;

typedef struct {
    HondaSeqRow rows[HONDA_SEQ_MAX_ROWS];
    uint8_t row_count;
    uint8_t selected;
    uint8_t list_offset;
    uint8_t picked_icons[5];
    uint8_t picked_count;
    char empty_hint[32];
    char status[24];
} HondaSeqModel;

struct SubGhzViewHondaSeq {
    View* view;
    SubGhzViewHondaSeqCallback callback;
    void* context;
};

static const Icon* honda_seq_icon(uint8_t icon) {
    if(icon == SubGhzHondaSeqIconUnlock) return &I_Unlock_7x8;
    if(icon == SubGhzHondaSeqIconLock) return &I_Lock_7x8;
    return NULL;
}

static void subghz_view_honda_seq_draw(Canvas* canvas, void* model) {
    HondaSeqModel* m = model;
    canvas_clear(canvas);
    canvas_set_color(canvas, ColorBlack);

    // Title bar
    canvas_draw_box(canvas, 0, 0, 128, 11);
    canvas_invert_color(canvas);
    canvas_set_font(canvas, FontSecondary);
    if(m->status[0]) {
        canvas_draw_str(canvas, 2, 9, m->status);
    } else {
        canvas_draw_str(canvas, 2, 9, "Honda Rollback!");
        if(m->picked_count) {
            char cnt[8];
            snprintf(cnt, sizeof(cnt), "%u/5", m->picked_count);
            canvas_draw_str_aligned(canvas, 126, 9, AlignRight, AlignBottom, cnt);
        }
    }
    canvas_invert_color(canvas);

    const bool scrollbar = m->row_count > HONDA_SEQ_VISIBLE;

    if(m->row_count == 0) {
        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(canvas, 64, 30, AlignCenter, AlignCenter, m->empty_hint);
    } else {
        for(uint8_t i = 0; i < HONDA_SEQ_VISIBLE && (i + m->list_offset) < m->row_count; i++) {
            const uint8_t idx = i + m->list_offset;
            const HondaSeqRow* row = &m->rows[idx];
            const uint8_t top = HONDA_SEQ_LIST_TOP + i * HONDA_SEQ_FRAME_H;
            const bool sel = idx == m->selected;
            if(sel) {
                canvas_set_color(canvas, ColorBlack);
                canvas_draw_box(canvas, 0, top, scrollbar ? 122 : 127, HONDA_SEQ_FRAME_H);
                canvas_set_color(canvas, ColorWhite);
                canvas_draw_dot(canvas, 0, top);
                canvas_draw_dot(canvas, 1, top);
                canvas_draw_dot(canvas, 0, top + 1);
                canvas_draw_dot(canvas, 0, top + HONDA_SEQ_FRAME_H - 1);
                canvas_draw_dot(canvas, scrollbar ? 121 : 126, top);
                canvas_draw_dot(canvas, scrollbar ? 121 : 126, top + HONDA_SEQ_FRAME_H - 1);
            } else {
                canvas_set_color(canvas, ColorBlack);
            }

            if(row->kind == HondaSeqRowReview) {
                char label[22];
                snprintf(label, sizeof(label), "Review %u presses", row->value);
                canvas_set_font(canvas, FontSecondary);
                canvas_draw_str(canvas, 4, top + 9, label);
            } else {
                const Icon* ic = honda_seq_icon(row->icon);
                if(ic) canvas_draw_icon(canvas, 4, top + 2, ic);
                char val[8];
                snprintf(val, sizeof(val), "%04X", row->value);
                canvas_set_font(canvas, FontPrimary);
                canvas_draw_str(canvas, 16, top + 10, val);
                canvas_set_font(canvas, FontSecondary);
                canvas_draw_str(
                    canvas,
                    48,
                    top + 10,
                    row->icon == SubGhzHondaSeqIconUnlock ? "Unlock" :
                    row->icon == SubGhzHondaSeqIconLock   ? "Lock" :
                                                            "Other");
            }
        }
        if(scrollbar) {
            canvas_set_color(canvas, ColorBlack);
            elements_scrollbar_pos(
                canvas,
                128,
                HONDA_SEQ_LIST_TOP,
                HONDA_SEQ_VISIBLE * HONDA_SEQ_FRAME_H,
                m->selected,
                m->row_count);
        }
    }

    canvas_set_color(canvas, ColorBlack);
    canvas_draw_line(canvas, 0, 50, 127, 50);
    canvas_set_font(canvas, FontSecondary);
    if(m->picked_count == 0) {
        canvas_draw_str(canvas, 2, 62, "Pick 2-5 presses");
    } else {
        uint8_t x = 2;
        for(uint8_t i = 0; i < m->picked_count; i++) {
            const Icon* ic = honda_seq_icon(m->picked_icons[i]);
            if(ic) canvas_draw_icon(canvas, x, 54, ic);
            x += 9;
        }
    }
}

static void subghz_view_honda_seq_fix_offset(HondaSeqModel* m) {
    if(m->selected < m->list_offset) m->list_offset = m->selected;
    if(m->selected >= m->list_offset + HONDA_SEQ_VISIBLE)
        m->list_offset = m->selected - (HONDA_SEQ_VISIBLE - 1u);
}

static bool subghz_view_honda_seq_input(InputEvent* event, void* context) {
    SubGhzViewHondaSeq* instance = context;
    if(event->type != InputTypeShort && event->type != InputTypeRepeat) {
        return false;
    }
    if(event->key == InputKeyBack) return false;

    bool handled = false;
    uint32_t emit = 0;
    bool do_emit = false;
    with_view_model(
        instance->view,
        HondaSeqModel * m,
        {
            if(event->key == InputKeyUp || event->key == InputKeyDown) m->status[0] = '\0';
            if(m->row_count == 0) {
                handled = (event->key == InputKeyUp || event->key == InputKeyDown);
            } else if(event->key == InputKeyUp) {
                if(m->selected > 0)
                    m->selected--;
                else
                    m->selected = m->row_count - 1u;
                subghz_view_honda_seq_fix_offset(m);
                handled = true;
            } else if(event->key == InputKeyDown) {
                if(m->selected + 1u < m->row_count)
                    m->selected++;
                else
                    m->selected = 0;
                subghz_view_honda_seq_fix_offset(m);
                handled = true;
            } else if(event->key == InputKeyOk) {
                emit = m->rows[m->selected].event;
                do_emit = true;
                handled = true;
            }
        },
        true);

    if(do_emit && instance->callback) instance->callback(instance->context, emit);
    return handled;
}

SubGhzViewHondaSeq* subghz_view_honda_seq_alloc(void) {
    SubGhzViewHondaSeq* instance = malloc(sizeof(SubGhzViewHondaSeq));
    instance->view = view_alloc();
    instance->callback = NULL;
    instance->context = NULL;
    view_allocate_model(instance->view, ViewModelTypeLocking, sizeof(HondaSeqModel));
    view_set_context(instance->view, instance);
    view_set_draw_callback(instance->view, subghz_view_honda_seq_draw);
    view_set_input_callback(instance->view, subghz_view_honda_seq_input);
    return instance;
}

void subghz_view_honda_seq_free(SubGhzViewHondaSeq* instance) {
    view_free(instance->view);
    free(instance);
}

View* subghz_view_honda_seq_get_view(SubGhzViewHondaSeq* instance) {
    return instance->view;
}

void subghz_view_honda_seq_set_callback(
    SubGhzViewHondaSeq* instance,
    SubGhzViewHondaSeqCallback callback,
    void* context) {
    instance->callback = callback;
    instance->context = context;
}

void subghz_view_honda_seq_reset(SubGhzViewHondaSeq* instance) {
    with_view_model(
        instance->view,
        HondaSeqModel * m,
        {
            m->row_count = 0;
            m->picked_count = 0;
            m->empty_hint[0] = '\0';
            m->status[0] = '\0';
        },
        false);
}

void subghz_view_honda_seq_set_review(SubGhzViewHondaSeq* instance, uint8_t count, uint32_t event) {
    if(count == 0) return;
    with_view_model(
        instance->view,
        HondaSeqModel * m,
        {
            if(m->row_count < HONDA_SEQ_MAX_ROWS) {
                HondaSeqRow* row = &m->rows[m->row_count++];
                row->kind = HondaSeqRowReview;
                row->icon = 0;
                row->value = count;
                row->event = event;
            }
        },
        false);
}

void subghz_view_honda_seq_add_row(
    SubGhzViewHondaSeq* instance,
    SubGhzHondaSeqIcon icon,
    uint16_t counter,
    uint32_t event) {
    with_view_model(
        instance->view,
        HondaSeqModel * m,
        {
            if(m->row_count < HONDA_SEQ_MAX_ROWS) {
                HondaSeqRow* row = &m->rows[m->row_count++];
                row->kind = HondaSeqRowCandidate;
                row->icon = (uint8_t)icon;
                row->value = counter;
                row->event = event;
            }
        },
        false);
}

void subghz_view_honda_seq_set_picked(
    SubGhzViewHondaSeq* instance,
    const uint8_t* icons,
    uint8_t n) {
    if(n > 5u) n = 5u;
    with_view_model(
        instance->view,
        HondaSeqModel * m,
        {
            m->picked_count = n;
            for(uint8_t i = 0; i < n; i++)
                m->picked_icons[i] = icons[i];
        },
        false);
}

void subghz_view_honda_seq_set_empty_hint(SubGhzViewHondaSeq* instance, const char* hint) {
    with_view_model(
        instance->view,
        HondaSeqModel * m,
        { strlcpy(m->empty_hint, hint ? hint : "", sizeof(m->empty_hint)); },
        false);
}

void subghz_view_honda_seq_set_status(SubGhzViewHondaSeq* instance, const char* status) {
    with_view_model(
        instance->view,
        HondaSeqModel * m,
        { strlcpy(m->status, status ? status : "", sizeof(m->status)); },
        true);
}

void subghz_view_honda_seq_commit(SubGhzViewHondaSeq* instance, uint8_t selected) {
    with_view_model(
        instance->view,
        HondaSeqModel * m,
        {
            if(m->row_count == 0) {
                m->selected = 0;
                m->list_offset = 0;
            } else {
                m->selected = selected < m->row_count ? selected : (uint8_t)(m->row_count - 1u);
                m->list_offset = 0;
                subghz_view_honda_seq_fix_offset(m);
            }
        },
        true);
}
