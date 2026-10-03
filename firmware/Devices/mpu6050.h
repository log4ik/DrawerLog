#ifndef DRAWERLOG_MPU6050_H
#define DRAWERLOG_MPU6050_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { BUS_OK, BUS_BUSY, BUS_NACK, BUS_TIMEOUT, BUS_ERROR, BUS_ID } bus_status_t;
typedef struct {
    void *ctx;
    bus_status_t (*start)(void *, uint8_t addr, uint8_t reg, uint8_t *data, size_t len, bool write);
    bus_status_t (*poll)(void *);
    void (*cancel)(void *);
} sensor_bus_t;
typedef struct { int32_t ax, ay, az, gx, gy, gz, temperature; } mpu_sample_t;
typedef struct {
    sensor_bus_t bus;
    unsigned stage;
    bool pending, online, diagnostic, diagnostic_ready;
    uint8_t diagnostic_addr, data[14], id;
    uint32_t started, next;
    bus_status_t status, diagnostic_status;
    mpu_sample_t sample;
} mpu6050_t;

void mpu_decode(const uint8_t data[14], mpu_sample_t *sample);
void mpu_init(mpu6050_t *dev, sensor_bus_t bus, uint32_t now);
/* Returns true for each new sample or failed regular transaction, never stale data. */
bool mpu_step(mpu6050_t *dev, uint32_t now);
bool mpu_diagnostic(mpu6050_t *dev, uint8_t address);
#endif
