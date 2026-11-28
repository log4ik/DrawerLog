#ifndef DRAWERLOG_JOURNAL_VIEW_H
#define DRAWERLOG_JOURNAL_VIEW_H
#include "drawer.h"
typedef struct {
    uint32_t next;
    unsigned left;
} journal_view_t;
static inline void journal_begin(journal_view_t *v, const drawer_t *d) {
    v->left = d->count;
    if (v->left)
        v->next = drawer_record(d, 0)->seq;
}
typedef enum { VIEW_END, VIEW_ROW, VIEW_LOST } view_result_t;
static inline view_result_t journal_next(journal_view_t *v, const drawer_t *d, drawer_record_t *out) {
    if (!v->left)
        return VIEW_END;
    /* Recovered, committed sequences can have gaps after power loss. */
    for (unsigned i = 0; i < d->count; ++i) {
        drawer_record_t const *row = drawer_record(d, i);
        if (row->seq == v->next) {
            *out = *row;
            if (--v->left) {
                drawer_record_t const *next = drawer_record(d, i + 1);
                if (!next) {
                    v->left = 0;
                    return VIEW_LOST;
                }
                v->next = next->seq;
            }
            return VIEW_ROW;
        }
    }
    v->left = 0;
    return VIEW_LOST;
}
#endif
