#ifndef DRAWERLOG_MEASURE_FOLD_H
#define DRAWERLOG_MEASURE_FOLD_H
#include <stdint.h>
/* SysTick resolves any number of TIM14 wraps; residual precision is TIM14's 1 us.
 * Tick must continue running, and successive calls must be less than 2^32 ms apart. */
static inline uint32_t measure_fold_delta(uint16_t before, uint16_t after, uint32_t elapsed_ms)
{
    uint32_t delta = (uint16_t)(after - before);
    uint32_t coarse = elapsed_ms * 1000U;
    if (coarse > delta + 32768U)
        delta += ((coarse - delta + 32768U) / 65536U) * 65536U;
    return delta;
}
#endif
