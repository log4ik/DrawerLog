#include "product.h"

typedef struct {
    QActive super;
    QTimeEvt timer;
    mpu6050_t imu;
    uint32_t previous, requested;
    unsigned queued;
} SensorAO;
static SensorAO sensor;
QActive *const Sensor = &sensor.super;
static QState waiting(SensorAO *me, QEvt const *e);
static QState transfer(SensorAO *me, QEvt const *e);
static QState active(SensorAO *me, QEvt const *e);
static QState initial(SensorAO *me, void const *par) {
    (void)par;
    mpu_init(&me->imu, drawer_bus(), now_ms());
    return Q_TRAN(&waiting);
}
void sensor_ctor(void) {
    QActive_ctor(Sensor, Q_STATE_CAST(&initial));
    QTimeEvt_ctorX(&sensor.timer, Sensor, PULSE, 0);
}
static void step(SensorAO *me) {
    uint32_t now = now_ms(), start = measure_us();
    if (me->queued && mpu_diagnostic(&me->imu, me->queued))
        me->queued = 0;
    if (mpu_step(&me->imu, now)) {
        drawer_record_t row = {.input = {.imu_fresh = true,
                                         .imu_valid = me->imu.online,
                                         .imu = me->imu.sample,
                                         .error = me->imu.status}};
        payload(Contact, SAMPLE, &row, 0, 0);
        if (!me->imu.online && me->queued) {
            notice(Console, PROBE_RESULT, me->queued, (unsigned)me->imu.status << 8);
            me->queued = 0;
        }
        if (me->imu.online) {
            if (me->previous)
                measure_period(8, now, me->previous + 100, 100, 5);
            measure_value(8, (now - me->imu.started) * 1000);
            me->previous = now;
        }
    }
    if (me->imu.diagnostic_ready) {
        notice(Console, PROBE_RESULT, me->imu.diagnostic_addr,
               (me->imu.diagnostic_status << 8) |
                   (me->imu.diagnostic_status == BUS_OK ? me->imu.data[0] : 0));
        notice(Console, PROBE_LATENCY, me->imu.diagnostic_addr, measure_us() - me->requested);
        me->imu.diagnostic_ready = false;
    }
    measure_work(1, start);
}
static QState active(SensorAO *me, QEvt const *e) {
    if (e->sig == PROBE) {
        unsigned addr = ((Notice const *)e)->a;
        if (!me->queued && !me->imu.diagnostic && me->imu.online) {
            me->queued = addr;
            me->requested = ((Notice const *)e)->b;
        } else
            notice(Console, PROBE_RESULT, addr, BUS_BUSY << 8);
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}
static QState waiting(SensorAO *me, QEvt const *e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        QTimeEvt_armX(&me->timer, 1, 0);
        return Q_HANDLED();
    case Q_EXIT_SIG:
        (void)QTimeEvt_disarm(&me->timer);
        return Q_HANDLED();
    case SLICE:
    case PULSE:
        step(me);
        if (me->imu.pending)
            return Q_TRAN(&transfer);
        (void)QTimeEvt_rearm(&me->timer, 1);
        return Q_HANDLED();
    }
    return Q_SUPER(&active);
}
static QState transfer(SensorAO *me, QEvt const *e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        more(Sensor);
        return Q_HANDLED();
    case SLICE:
        /* Process at most eight already-due wire phases in one RTC step. */
        for (unsigned phase = 0; phase < 8; ++phase) {
            step(me);
            if (!me->imu.pending)
                return Q_TRAN(&waiting);
            if (!drawer_bus_edge_ready())
                break;
        }
        more(Sensor);
        return Q_HANDLED();
    }
    return Q_SUPER(&active);
}
