#ifndef DRAWERLOG_MEASURE_ANCHOR_H
#define DRAWERLOG_MEASURE_ANCHOR_H
#include <stdint.h>
/* Choose the unique absolute 16-bit phase nearest the independent coarse clock.
 * The coarse clock error must stay strictly below half a TIM14 wrap (32768 us).
 * No accumulated deltas and no pending-UIF inference are involved. */
static inline uint32_t measure_anchor(uint32_t coarse_us, uint16_t phase_us)
{
    return coarse_us + (int16_t)(phase_us - (uint16_t)coarse_us);
}
#endif
