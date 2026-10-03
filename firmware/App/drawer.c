#include "drawer.h"
#include <string.h>

void drawer_init(drawer_t *d, uint32_t now)
{
    memset(d, 0, sizeof(*d));
    d->changed = now;
    d->shock_armed = true;
}

uint32_t drawer_millivolts(uint16_t adc) { return (uint32_t)adc * 3300U / 4095U; }

const drawer_record_t *drawer_record(const drawer_t *d, unsigned index)
{
    if (index >= d->count) return 0;
    return &d->journal[(d->head + 32U - d->count + index) % 32U];
}

uint32_t drawer_step(drawer_t *d, uint32_t now, bool low, const drawer_input_t *in)
{
    uint32_t events = 0;
    if (low != d->raw) { d->raw = low; d->changed = now; }
    if (d->open != low && (uint32_t)(now - d->changed) >= 40U) {
        d->open = low;
        events |= low ? EV_OPEN : EV_CLOSE;
    }
    if (in && in->adc_fresh) {
        d->latest.adc = in->adc;
        d->latest.adc_valid = in->adc_valid;
        if (!in->adc_valid) {
            if (!d->adc_failed) events |= EV_ADC_ERROR;
            d->adc_failed = true;
        } else {
            if (d->adc_failed) events |= EV_ADC_RECOVER;
            d->adc_failed = false;
            if (!d->light && in->adc <= 1200U) { d->light = true; events |= EV_LIGHT_ON; }
            if (d->light && in->adc >= 1800U) { d->light = false; events |= EV_LIGHT_OFF; }
        }
    }
    if (in && in->imu_fresh) {
        d->latest.imu_valid = in->imu_valid;
        d->latest.error = in->error;
        if (!in->imu_valid) {
            if (!d->imu_failed) events |= EV_MPU_ERROR;
            d->imu_failed = true;
            d->tilt_pending = false;
        } else {
            d->latest.imu = in->imu;
            if (d->imu_failed) events |= EV_MPU_RECOVER;
            d->imu_failed = false;
            int64_t x = in->imu.ax, y = in->imu.ay, z = in->imu.az;
            int64_t norm2 = x*x + y*y + z*z;
            if (norm2 <= 1200LL*1200) d->shock_armed = true;
            if (norm2 >= 1500LL*1500 && d->shock_armed &&
                (!d->shocked || (uint32_t)(now - d->shock_at) >= 500U)) {
                events |= EV_SHOCK;
                d->shock_armed = false;
                d->shocked = true;
                d->shock_at = now;
            }
            if (norm2 < 800LL*800 || norm2 > 1200LL*1200) d->tilt_pending = false;
            else if (!d->tilted && z < 866) {
                if (!d->tilt_pending) { d->tilt_since = now; d->tilt_pending = true; }
                if ((uint32_t)(now - d->tilt_since) >= 300U) { d->tilted = true; events |= EV_TILT; }
            } else {
                d->tilt_pending = false;
                if (d->tilted && z >= 940) { d->tilted = false; events |= EV_LEVEL; }
            }
        }
    }
    if (events) {
        drawer_record_t *r = &d->journal[d->head];
        *r = (drawer_record_t){.seq=++d->sequence, .ms=now, .flags=events,
            .open=d->open, .light=d->light, .input=d->latest};
        d->head = (d->head + 1U) % 32U;
        if (d->count < 32U) ++d->count;
    }
    return events;
}
