#include "measure.h"
#include "measure_fold.h"
static uint16_t previous_tick;
static uint32_t extended_tick, previous_ms;
extern uint32_t _estack, _Min_Stack_Size;
void measure_init(void)
{
    previous_ms = HAL_GetTick(); previous_tick = (uint16_t)TIM14->CNT; extended_tick = 0;
}
/* Foreground only; SysTick resolves TIM14 wraps while interrupts are enabled. */
uint32_t measure_us(void)
{
    uint16_t now = (uint16_t)TIM14->CNT;
    uint32_t ms = HAL_GetTick();
    extended_tick += measure_fold_delta(previous_tick, now, ms - previous_ms);
    previous_tick = now; previous_ms = ms;
    return extended_tick;
}
void measure_add(measurement_t *s, uint32_t elapsed)
{
    if (!s->count || elapsed < s->min) s->min = elapsed;
    if (elapsed > s->max) s->max = elapsed;
    ++s->count; s->sum += elapsed;
}
void measure_release(measurement_t *s, uint32_t now, uint32_t due, uint32_t period, uint32_t deadline)
{
    uint32_t late = now - due;
    if (late > s->late_max) s->late_max = late;
    s->skipped += late / period;
    if (late > deadline) ++s->deadline_miss;
    if (s->previous) {
        int32_t jitter = (int32_t)(now - s->previous) - (int32_t)period;
        if (jitter < s->jitter_min) s->jitter_min = jitter;
        if (jitter > s->jitter_max) s->jitter_max = jitter;
    }
    s->previous = now;
}
static uint32_t *bottom(void) { return (uint32_t *)((uintptr_t)&_estack - (uintptr_t)&_Min_Stack_Size); }
void measure_paint(void)
{
    uint32_t *sp = (uint32_t *)__get_MSP();
    for (uint32_t *p = bottom(); p < sp - 16; ++p) *p = 0xdecafbadU;
}
uint32_t measure_stack(void)
{
    uint32_t *p = bottom();
    while (p < &_estack && *p == 0xdecafbadU) ++p;
    return (uint32_t)((uintptr_t)&_estack - (uintptr_t)p);
}
