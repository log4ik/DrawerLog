#ifndef DRAWERLOG_MEASURE_H
#define DRAWERLOG_MEASURE_H
#include "main.h"
typedef struct {
    uint32_t count, min, max, late_max, skipped, deadline_miss;
    uint64_t sum;
    int32_t jitter_min, jitter_max;
    uint32_t previous;
} measurement_t;
void measure_init(void);
uint32_t measure_us(void);
void measure_add(measurement_t *s, uint32_t elapsed);
void measure_release(measurement_t *s, uint32_t now, uint32_t due, uint32_t period, uint32_t deadline);
void measure_paint(void);
uint32_t measure_stack(void);
#endif
