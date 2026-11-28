#include "product.h"
#include <string.h>
#include "journal_view.h"

typedef struct {
    QActive super;
    QTimeEvt pulse;
    drawer_t drawer;
    drawer_input_t sample;
    journal_view_t dump;
    uint32_t boot, due, adc_due, adc_start, state_at, edge, previous, first_adc, first_imu;
    bool adc_pending, adc_tested, low;
} ContactAO;
static ContactAO contact;
QActive *const Contact = &contact.super;
static QState restoring(ContactAO *me, QEvt const *e);
static QState observing(ContactAO *me, QEvt const *e);
static QState closed(ContactAO *me, QEvt const *e);
static QState opened(ContactAO *me, QEvt const *e);
static QState initial(ContactAO *me, void const *par) {
    (void)par;
    drawer_init(&me->drawer, now_ms());
    return Q_TRAN(&restoring);
}
void contact_ctor(void) {
    QActive_ctor(Contact, Q_STATE_CAST(&initial));
    QTimeEvt_ctorX(&contact.pulse, Contact, PULSE, 0);
}
static void recover(drawer_t *d, const drawer_record_t *row) {
    unsigned i = d->count;
    if (i == 32) {
        if ((int32_t)(row->seq - d->journal[0].seq) <= 0)
            return;
        memmove(d->journal, d->journal + 1, 31 * sizeof(*row));
        --i;
    }
    while (i && (int32_t)(row->seq - d->journal[i - 1].seq) < 0) {
        d->journal[i] = d->journal[i - 1];
        --i;
    }
    d->journal[i] = *row;
    if (d->count < 32)
        ++d->count;
    d->head = d->count % 32U;
    d->sequence = d->journal[d->count - 1].seq;
}
static QState restoring(ContactAO *me, QEvt const *e) {
    switch (e->sig) {
    case RESTORE:
        recover(&me->drawer, &((Payload const *)e)->row);
        return Q_HANDLED();
    case SAMPLE:
        me->sample = ((Payload const *)e)->row.input;
        if (!me->first_imu && me->sample.imu_valid)
            me->first_imu = now_ms();
        return Q_HANDLED();
    case ARCHIVE_READY:
        me->boot = ((Notice const *)e)->a;
        notice(Console, ARCHIVE_READY, me->boot, (me->drawer.count << 8) | ((Notice const *)e)->b);
        me->due = me->adc_due = now_ms();
        QTimeEvt_armX(&me->pulse, 1, 1);
        return Q_TRAN(&closed);
    }
    return Q_SUPER(&QHsm_top);
}
static uint32_t capture(ContactAO *me) {
    uint32_t now = now_ms(), start = measure_us();
    bool low = board_contact();
    if (low != me->low) {
        me->low = low;
        me->edge = start;
    }
    measure_value(0, me->previous ? start - me->previous : 0);
    me->previous = start;
    measure_period(2, now, me->due, 1, 2);
    me->due = now + 1;
    if (!me->adc_pending && (int32_t)(now - me->adc_due) >= 0) {
        measure_period(3, now, me->adc_due, 100, 5);
        me->adc_due += ((now - me->adc_due) / 100U + 1U) * 100U;
        me->adc_start = now;
        board_adc_start();
        me->adc_pending = true;
    }
    if (me->adc_pending) {
        bool done = board_adc_read(&me->sample.adc);
        if (done || now - me->adc_start >= 5) {
            me->adc_tested = true;
            me->sample.adc_valid = done;
            if (done && !me->first_adc)
                me->first_adc = now;
            me->sample.adc_fresh = true;
            me->adc_pending = false;
            board_adc_end();
            measure_value(3, (now - me->adc_start) * 1000U);
        }
    }
    uint32_t flags = drawer_step(&me->drawer, now, low, &me->sample);
    me->sample.adc_fresh = me->sample.imu_fresh = false;
    if (flags) {
        drawer_record_t *row = &me->drawer.journal[(me->drawer.head + 31) % 32];
        row->boot = me->boot;
        uint32_t latency = 0;
        if (flags & (EV_OPEN | EV_CLOSE)) {
            board_indicator(me->drawer.open, me->drawer.imu_failed || me->drawer.adc_failed);
            latency = measure_us() - me->edge;
            measure_value(7, latency);
        }
        payload(Storage, STORE, row, 0, 0);
        payload(Console, LOG_RECORD, row, me->edge, latency);
    }
    board_indicator(me->drawer.open, me->drawer.imu_failed || me->drawer.adc_failed);
    if (me->adc_tested && now - me->state_at >= 1000U) {
        drawer_record_t view = {
            .ms = now, .open = me->drawer.open, .light = me->drawer.light, .input = me->drawer.latest};
        payload(Console, SNAPSHOT, &view, me->drawer.count | (me->first_adc << 8), me->first_imu);
        me->state_at = now;
    }
    measure_work(2, start);
    return flags;
}
static QState observing(ContactAO *me, QEvt const *e) {
    switch (e->sig) {
    case SAMPLE:
        me->sample.imu = ((Payload const *)e)->row.input.imu;
        me->sample.error = ((Payload const *)e)->row.input.error;
        me->sample.imu_fresh = true;
        if (!me->first_imu && ((Payload const *)e)->row.input.imu_valid)
            me->first_imu = now_ms();
        me->sample.imu_valid = ((Payload const *)e)->row.input.imu_valid;
        return Q_HANDLED();
    case DUMP:
        journal_begin(&me->dump, &me->drawer);
        /* fall through */
    case DUMP_NEXT: {
        drawer_record_t row;
        view_result_t status = journal_next(&me->dump, &me->drawer, &row);
        if (status == VIEW_ROW)
            payload(Console, DUMP_ROW, &row, 0, 0);
        else
            notice(Console, DUMP_END, status == VIEW_LOST, me->dump.next);
        return Q_HANDLED();
    }
    }
    return Q_SUPER(&QHsm_top);
}
static QState closed(ContactAO *me, QEvt const *e) {
    if (e->sig == PULSE) {
        if (capture(me) & EV_OPEN)
            return Q_TRAN(&opened);
        return Q_HANDLED();
    }
    return Q_SUPER(&observing);
}
static QState opened(ContactAO *me, QEvt const *e) {
    if (e->sig == PULSE) {
        if (capture(me) & EV_CLOSE)
            return Q_TRAN(&closed);
        return Q_HANDLED();
    }
    return Q_SUPER(&observing);
}
