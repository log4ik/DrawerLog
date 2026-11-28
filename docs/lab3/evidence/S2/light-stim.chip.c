#include "wokwi-api.h"
static pin_t out,mark;static timer_t finish,repeat;
static void off(void *ctx){(void)ctx;pin_dac_write(out,2.75f);pin_write(mark,LOW);}
static void on(void *ctx){(void)ctx;pin_dac_write(out,0.55f);pin_write(mark,HIGH);timer_start(finish,4000000,false);}
static void first(void *ctx){on(ctx);timer_start(repeat,600000000,true);}
void chip_init(void){out=pin_init("OUT",ANALOG);mark=pin_init("MARK",OUTPUT_LOW);pin_dac_write(out,2.75f);timer_config_t a={.callback=off},b={.callback=on},c={.callback=first};finish=timer_init(&a);repeat=timer_init(&b);timer_t start=timer_init(&c);timer_start(start,90000000,false);}
