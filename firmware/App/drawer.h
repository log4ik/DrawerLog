#ifndef DRAWERLOG_DRAWER_H
#define DRAWERLOG_DRAWER_H
#include <stdbool.h>
#include <stdint.h>
#include "mpu6050.h"

enum {
    EV_OPEN = 1U, EV_CLOSE = 2U, EV_LIGHT_ON = 4U, EV_LIGHT_OFF = 8U,
    EV_SHOCK = 16U, EV_TILT = 32U, EV_LEVEL = 64U,
    EV_MPU_ERROR = 128U, EV_MPU_RECOVER = 256U,
    EV_ADC_ERROR = 512U, EV_ADC_RECOVER = 1024U
};
typedef struct {
    bool imu_fresh, adc_fresh, imu_valid, adc_valid;
    uint16_t adc;
    mpu_sample_t imu;
    bus_status_t error;
} drawer_input_t;
typedef struct {
    uint32_t seq, ms, flags, boot;
    bool open, light;
    drawer_input_t input;
} drawer_record_t;
typedef struct {
    bool raw, open, light, tilted, tilt_pending, shock_armed, shocked;
    bool imu_failed, adc_failed;
    uint32_t changed, tilt_since, shock_at, sequence;
    drawer_input_t latest;
    drawer_record_t journal[32];
    unsigned head, count;
} drawer_t;
void drawer_init(drawer_t *d, uint32_t now);
uint32_t drawer_step(drawer_t *d, uint32_t now, bool contact_low, const drawer_input_t *input);
const drawer_record_t *drawer_record(const drawer_t *d, unsigned oldest_index);
uint32_t drawer_millivolts(uint16_t adc);
#endif
