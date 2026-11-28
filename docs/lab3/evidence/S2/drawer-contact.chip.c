#include "wokwi-api.h"
static pin_t output;
static timer_t pulse_end;
static void release(void *ctx) { (void)ctx; pin_write(output, HIGH); }
static void press(void *ctx) { (void)ctx; pin_write(output, LOW); timer_start(pulse_end, 200000, false); }
void chip_init(void) {
 output = pin_init("OUT", OUTPUT_HIGH);
 timer_config_t end = { .callback = release };
 timer_config_t begin = { .callback = press };
 pulse_end = timer_init(&end);
 timer_t interval = timer_init(&begin);
 timer_start(interval, 60000000, true);
}
