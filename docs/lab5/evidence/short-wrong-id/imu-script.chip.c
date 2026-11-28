#include "wokwi-api.h"
static uint8_t registers[128], pointer;
static bool expect_register;
static uint32_t ms;
static pin_t marker;
static void word(unsigned reg, int16_t value) { registers[reg]=(uint16_t)value>>8; registers[reg+1]=(uint16_t)value; }
static bool connect_bus(void *unused, uint32_t address, bool read)
{
    (void)unused; (void)address; if (!read) expect_register = true; return true;
}
static bool write_bus(void *unused, uint8_t byte)
{
    (void)unused;
    if (expect_register) { pointer=byte&127; expect_register=false; }
    else { registers[pointer]=byte; pointer=(pointer+1)&127; }
    return true;
}
static uint8_t read_bus(void *unused) { (void)unused; uint8_t value=registers[pointer]; pointer=(pointer+1)&127; return value; }
static void update(void *unused)
{
    (void)unused; ms += 100; if (ms >= 1500U) registers[0x75]=0x68; unsigned phase = ms % 10000;
    bool shock = phase >= 5000 && phase < 6000, tilt = phase >= 7000 && phase < 8000;
    word(0x3b, shock ? 24576 : tilt ? 11698 : 0); word(0x3f, tilt ? 11469 : 16384);
    pin_write(marker, shock || tilt ? HIGH : LOW);
}
void chip_init(void)
{
    registers[0x75]=0x71; word(0x3f,16384); marker=pin_init("MARK",OUTPUT_LOW);
    i2c_config_t bus={.address=0x68,.scl=pin_init("SCL",INPUT_PULLUP),.sda=pin_init("SDA",INPUT_PULLUP),.connect=connect_bus,.write=write_bus,.read=read_bus};
    i2c_init(&bus); timer_config_t config={.callback=update}; timer_t clock=timer_init(&config); timer_start(clock,100000,true);
}
