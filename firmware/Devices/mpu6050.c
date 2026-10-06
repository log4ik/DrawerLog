#include "mpu6050.h"
#include <string.h>

static int32_t signed16(const uint8_t *p)
{
    uint32_t value = ((uint32_t)p[0] << 8) | p[1];
    return value < 32768U ? (int32_t)value : (int32_t)value - 65536;
}

void mpu_decode(const uint8_t data[14], mpu_sample_t *s)
{
    s->ax = signed16(data) * 1000 / 16384;
    s->ay = signed16(data + 2) * 1000 / 16384;
    s->az = signed16(data + 4) * 1000 / 16384;
    s->temperature = 3653 + signed16(data + 6) * 100 / 340;
    s->gx = signed16(data + 8) * 1000 / 131;
    s->gy = signed16(data + 10) * 1000 / 131;
    s->gz = signed16(data + 12) * 1000 / 131;
}

void mpu_init(mpu6050_t *d, sensor_bus_t bus, uint32_t now)
{
    memset(d, 0, sizeof(*d));
    d->bus = bus;
    d->next = now;
    d->status = BUS_BUSY;
}

bool mpu_diagnostic(mpu6050_t *d, uint8_t address)
{
    if (d->pending || d->stage != 6 || d->diagnostic) return false;
    d->diagnostic = true;
    d->diagnostic_ready = false;
    d->diagnostic_addr = address;
    return true;
}

static bool finish(mpu6050_t *d, bus_status_t status, uint32_t now)
{
    d->pending = false;
    if (d->diagnostic) {
        d->diagnostic_status = status;
        d->diagnostic_ready = true;
        d->diagnostic = false;
        return false;
    }
    if (status != BUS_OK) {
        d->online = false;
        d->status = status;
        d->stage = 0;
        d->next = now + 1000U;
        return true;
    }
    if (d->stage == 0) {
        d->id = d->data[0];
        if (d->id != 0x68) return finish(d, BUS_ID, now);
    }
    if (d->stage == 7) {
        mpu_decode(d->data, &d->sample);
        d->online = true;
        d->status = BUS_OK;
        d->stage = 6;
        d->next = d->started + 100U;
        return true;
    }
    ++d->stage;
    /* Datasheet allows up to 30 ms gyro startup after wake; wait 50 ms. */
    if (d->stage == 2) d->next = now + 50U;
    return false;
}

bool mpu_step(mpu6050_t *d, uint32_t now)
{
    if (d->pending) {
        bus_status_t status = d->bus.poll(d->bus.ctx);
        if (status == BUS_BUSY) {
            if ((uint32_t)(now - d->started) < 200U) return false;
            d->bus.cancel(d->bus.ctx);
            status = BUS_TIMEOUT;
        }
        return finish(d, status, now);
    }
    if (!d->diagnostic && (int32_t)(now - d->next) < 0) return false;
    if (d->stage == 6 && !d->diagnostic) d->stage = 7;
    static const uint8_t regs[] = {0x75, 0x6B, 0x1A, 0x19, 0x1B, 0x1C};
    static const uint8_t values[] = {0, 1, 3, 9, 0, 0};
    uint8_t address = d->diagnostic ? d->diagnostic_addr : 0x68;
    uint8_t reg = d->diagnostic ? 0x75 : d->stage == 7 ? 0x3B : regs[d->stage];
    bool write = !d->diagnostic && d->stage > 0 && d->stage < 6;
    size_t length = d->stage == 7 && !d->diagnostic ? 14U : 1U;
    if (write) d->data[0] = values[d->stage];
    bus_status_t status = d->bus.start(d->bus.ctx, address, reg, d->data, length, write);
    if (status != BUS_OK) return finish(d, status, now);
    d->pending = true;
    d->started = now;
    return false;
}
