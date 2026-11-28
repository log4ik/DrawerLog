#include "wokwi-api.h"
static pin_t contact, adc, sda_fault, scl_fault, mark;
static uint32_t mode, fault_kind, ms, next_contact = 1000, release_contact;
static uint32_t random_state = 0x44524157;
static void update(void *unused)
{
    (void)unused; ms += 100;
    bool press = false; unsigned value = mode == 0 ? 4095 : 3000;
    if (mode == 1) {
        press = ms >= 60000 && ms % 60000 < 200;
        if (ms >= 600000 && ms % 600000 < 4000) value = 900;
    } else if (mode >= 2) {
        if (ms >= next_contact) {
            release_contact = ms + 200;
            random_state ^= random_state << 13; random_state ^= random_state >> 17; random_state ^= random_state << 5;
            next_contact = ms + 700 + (random_state % 9) * 100;
        }
        press = ms < release_contact;
        if (mode == 3) {
            unsigned cycle = ms % 10000;
            value = cycle >= 5000 && cycle < 8000 ? 900 : 3000;
            /* Separate dark-open, closed-light, and repeated combined stimuli. */
            press = (cycle >= 1000 && cycle < 1200) || (cycle >= 5000 && cycle < 5200);
        }
    }
    pin_write(contact, press ? LOW : HIGH);
    /* Wokwi's normalized DAC/ADC scale is 0..5; this is a model input scale. */
    pin_dac_write(adc, (float)value * 5.0f / 4095.0f);
    bool fault = mode == 4 && ((ms < 2500) || (ms >= 10000 && ms < 13000));
    pin_mode(sda_fault, fault && fault_kind == 1 ? OUTPUT_LOW : INPUT);
    pin_mode(scl_fault, fault && fault_kind == 2 ? OUTPUT_LOW : INPUT);
    pin_write(mark, fault ? HIGH : LOW);
}
void chip_init(void)
{
    mode = attr_read(attr_init("mode", 0)); fault_kind = attr_read(attr_init("faultKind", 1));
    contact = pin_init("CONTACT", OUTPUT_HIGH); adc = pin_init("ADC", ANALOG);
    sda_fault = pin_init("SDA", INPUT); scl_fault = pin_init("SCL", INPUT); mark = pin_init("MARK", OUTPUT_LOW);
    /* Startup-not-ready is present from time zero, before the first I2C probe. */
    if (mode == 4) {
        pin_mode(fault_kind == 1 ? sda_fault : scl_fault, OUTPUT_LOW);
        pin_write(mark, HIGH);
    }
    pin_dac_write(adc, (mode == 0 ? 4095.0f : 3000.0f) * 5.0f / 4095.0f);
    timer_config_t config = {.callback = update}; timer_t clock = timer_init(&config); timer_start(clock, 100000, true);
}
