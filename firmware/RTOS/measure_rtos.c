#include "measure.h"
#include "measure_anchor.h"
static uint32_t epoch_ms;
static uint32_t clock_previous, clock_failure[6];
extern uint8_t _estack;
extern uint32_t _Min_Stack_Size;
void measure_init(void)
{
    TIM14->CNT = 0; TIM14->SR = 0; TIM14->DIER = 0;
    HAL_NVIC_DisableIRQ(TIM14_IRQn);
    epoch_ms = HAL_GetTick();
}
/* Absolute HAL epoch chooses the wrap; TIM14 gives the fine phase.
 * Independent VCD checks must bound HAL/TIM14 drift below 32.768 ms. */
uint32_t measure_us(void)
{
    uint32_t mask = __get_PRIMASK(); __disable_irq();
    uint32_t coarse = (HAL_GetTick() - epoch_ms) * 1000U;
    uint16_t phase = (uint16_t)TIM14->CNT;
    uint32_t result = measure_anchor(coarse, phase);
    if (clock_previous && (int32_t)(result - clock_previous) < 0) {
        if (!clock_failure[0]) {
            clock_failure[1] = clock_previous; clock_failure[2] = result;
            clock_failure[3] = coarse; clock_failure[4] = phase;
            clock_failure[5] = __get_IPSR();
            GPIOA->BSRR = GPIO_PIN_7;
        }
        ++clock_failure[0];
    }
    clock_previous = result;
    __set_PRIMASK(mask);
    return result;
}
void measure_clock_status(uint32_t snapshot[6])
{
    uint32_t mask = __get_PRIMASK(); __disable_irq();
    for (unsigned i = 0; i < 6; ++i) snapshot[i] = clock_failure[i];
    __set_PRIMASK(mask);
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
    while (p < (uint32_t *)&_estack && *p == 0xdecafbadU) ++p;
    return (uint32_t)((uintptr_t)&_estack - (uintptr_t)p);
}
