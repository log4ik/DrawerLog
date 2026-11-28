#include <assert.h>
#include <stdio.h>
#include "journal_view.h"
static void append(drawer_t *d, uint32_t seq) {
    d->journal[d->head] = (drawer_record_t){.seq = seq};
    d->head = (d->head + 1) % 32;
    if (d->count < 32)
        ++d->count;
}
int main(void) {
    drawer_t d = {0};
    journal_view_t view;
    drawer_record_t row;
    journal_begin(&view, &d);
    assert(journal_next(&view, &d, &row) == VIEW_END);
    for (unsigned i = 0; i < 32; i++)
        append(&d, UINT32_MAX - 20 + i);
    journal_begin(&view, &d);
    assert(journal_next(&view, &d, &row) == VIEW_ROW && row.seq == UINT32_MAX - 20);
    append(&d, 11);
    for (unsigned i = 1; i < 32; i++) {
        assert(journal_next(&view, &d, &row) == VIEW_ROW);
        assert(row.seq == UINT32_MAX - 20 + i);
    }
    assert(journal_next(&view, &d, &row) == VIEW_END);
    journal_begin(&view, &d);
    append(&d, 13);
    assert(journal_next(&view, &d, &row) == VIEW_LOST);
    journal_begin(&view, &d);
    for (unsigned i = 0; i < 32; ++i)
        assert(journal_next(&view, &d, &row) == VIEW_ROW);
    assert(row.seq == 13);
    puts("PASS empty, wrap, gap, concurrent append and overwritten dump");
}
