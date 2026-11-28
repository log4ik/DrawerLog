#include "product.h"
#include "sd_stream.h"
#include <string.h>

typedef struct {
    QActive super;
    sd_stream_t sd;
    archive_t journal;
    unsigned rejected, scan, next, newest_slot, reclaim_left;
    uint32_t newest, boot, start_us, used[2];
    bool found, verifying, erasing;
} Store;
static Store store;
QActive *const Storage = &store.super;
static QState mounting(Store *me, QEvt const *e);
static QState ready(Store *me, QEvt const *e);
static QState writing(Store *me, QEvt const *e);
static QState failed(Store *me, QEvt const *e);
static QState initial(Store *me, void const *par) {
    (void)par;
    sd_board_init(&me->sd);
    sd_begin(&me->sd, SD_INIT, 0, now_ms());
    return Q_TRAN(&mounting);
}
void storage_ctor(void) { QActive_ctor(Storage, Q_STATE_CAST(&initial)); }
static QState mounting(Store *me, QEvt const *e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        more(Storage);
        return Q_HANDLED();
    case SLICE: {
        uint32_t start = measure_us();
        sd_result_t r = sd_pump(&me->sd, now_ms());
        measure_useful(start);
        if (r == SD_FAILED) {
            notice(Contact, ARCHIVE_READY, 1, 0);
            notice(Console, STORE_FAIL, 0, 0);
            return Q_TRAN(&failed);
        }
        if (r == SD_DONE) {
            if (me->sd.operation == SD_READ) {
                archive_entry_t *entry = &me->sd.entry;
                for (unsigned i = 0; i < 16; ++i) {
                    if (entry->word[i] != UINT32_MAX) {
                        me->used[me->scan / 32] |= 1UL << (me->scan % 32);
                        break;
                    }
                }
                if (archive_valid(entry)) {
                    drawer_record_t row;
                    archive_unpack(entry, &row);
                    payload(Contact, RESTORE, &row, 0, 0);
                    if (!me->found || (int32_t)(row.seq - me->newest) > 0) {
                        me->found = true;
                        me->newest = row.seq;
                        me->boot = row.boot;
                        me->newest_slot = me->scan;
                    }
                } else if (entry->word[0] != UINT32_MAX)
                    ++me->rejected;
                ++me->scan;
            }
            if (me->scan == 64) {
                me->next = me->found ? (me->newest_slot + 1U) % 64U : 0U;
                while (me->next % 32 && (me->used[me->next / 32] & (1UL << (me->next % 32))))
                    me->next = (me->next + 1U) % 64U;
                me->journal.boot = me->boot + 1U;
                notice(Contact, ARCHIVE_READY, me->journal.boot, (me->rejected << 16) | me->next);
                return Q_TRAN(&ready);
            }
            sd_begin(&me->sd, SD_READ, me->scan, now_ms());
        }
        more(Storage);
        return Q_HANDLED();
    }
    }
    return Q_SUPER(&QHsm_top);
}
static void start_write(Store *me) {
    me->start_us = measure_us();
    me->reclaim_left = me->next % 32U == 0 ? 32U : 0U;
    me->erasing = me->reclaim_left != 0;
    me->verifying = false;
    if (me->erasing)
        memset(&me->sd.entry, 0xff, sizeof(me->sd.entry));
    else
        me->sd.entry = me->journal.queue[me->journal.head];
    sd_begin(&me->sd, SD_WRITE, me->next, now_ms());
}
static QState ready(Store *me, QEvt const *e) {
    if (e->sig == STORE) {
        archive_enqueue(&me->journal, &((Payload const *)e)->row);
        start_write(me);
        return Q_TRAN(&writing);
    }
    return Q_SUPER(&QHsm_top);
}
static QState writing(Store *me, QEvt const *e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        archive_marker(true);
        more(Storage);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        archive_marker(false);
        return Q_HANDLED();
    case STORE:
        if (!archive_enqueue(&me->journal, &((Payload const *)e)->row))
            notice(Console, STORE_FAIL, ((Payload const *)e)->row.seq, 1);
        return Q_HANDLED();
    case SLICE: {
        uint32_t start = measure_us();
        sd_result_t r = sd_pump(&me->sd, now_ms());
        measure_useful(start);
        if (r == SD_DONE && !me->verifying) {
            me->verifying = true;
            sd_begin(&me->sd, SD_READ, me->sd.slot, now_ms());
        } else if (r == SD_DONE) {
            archive_entry_t *expected = &me->journal.queue[me->journal.head];
            bool valid = true;
            if (me->erasing) {
                for (unsigned i = 0; i < 16; ++i)
                    valid &= me->sd.entry.word[i] == UINT32_MAX;
            } else
                valid =
                    !memcmp(expected, &me->sd.entry, sizeof(*expected)) && archive_valid(&me->sd.entry);
            if (!valid)
                r = SD_FAILED;
            else if (me->erasing) {
                --me->reclaim_left;
                me->erasing = me->reclaim_left != 0;
                me->verifying = false;
                if (!me->erasing)
                    me->sd.entry = *expected;
                sd_begin(&me->sd, SD_WRITE, me->erasing ? me->next + 32U - me->reclaim_left : me->next,
                         now_ms());
            } else {
                notice(Console, STORE_OK, expected->word[1], now_ms() - expected->word[2]);
                measure_value(4, measure_us() - me->start_us);
                me->next = (me->next + 1U) % 64U;
                me->journal.head = (me->journal.head + 1U) % 4U;
                if (!--me->journal.count)
                    return Q_TRAN(&ready);
                start_write(me);
            }
        }
        if (r == SD_FAILED) {
            for (unsigned i = 0; i < me->journal.count; ++i)
                notice(Console, STORE_FAIL, me->journal.queue[(me->journal.head + i) % 4U].word[1], 0);
            return Q_TRAN(&failed);
        }
        more(Storage);
        return Q_HANDLED();
    }
    }
    return Q_SUPER(&QHsm_top);
}
static QState failed(Store *me, QEvt const *e) {
    if (e->sig == STORE) {
        notice(Console, STORE_FAIL, ((Payload const *)e)->row.seq, 1);
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}
