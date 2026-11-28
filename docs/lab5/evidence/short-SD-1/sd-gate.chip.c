#include "wokwi-api.h"
static pin_t cs_in,cs_out,clk,mosi,marker;
static bool injected,blocked,write_command,token_seen,armed,record_write;
static unsigned bits,skip,data_bytes;
static uint32_t cut_bytes;
static uint8_t byte;
static void cs_changed(void *u,pin_t pin,uint32_t value) {
    (void)u;(void)pin;
    if(!blocked)pin_write(cs_out,value);
    if(!value && !injected)armed=get_sim_nanos_d()>=5000000000.0;
    if(value){bits=0;byte=0;skip=0;write_command=false;token_seen=false;data_bytes=0;armed=false;record_write=false;}
}
static void clock_changed(void *u,pin_t pin,uint32_t value) {
    (void)u;(void)pin;(void)value;
    if(injected || !armed || pin_read(cs_in))return;
    byte=(uint8_t)((byte<<1)|(pin_read(mosi)&1U));
    if(++bits<8)return;
    bits=0;
    if(!write_command && byte==0x58) {write_command=true;skip=5;}
    else if(write_command && skip) --skip;
    else if(write_command && !token_seen && byte==0xfe)token_seen=true;
    else if(token_seen) {
      ++data_bytes;
      if(data_bytes==1)record_write=byte==0x44; /* canonical DRL3 tag, not an FF reclaim sector */
      if(record_write && data_bytes==cut_bytes) {
        /* Preserve the interrupted medium until native Stop/writeback.
         * A separate restart uses a copy of that image with this gate removed. */
        injected=true;blocked=true;pin_write(marker,HIGH);pin_write(cs_out,HIGH);
      }
    }
    byte=0;
}
void chip_init(void) {
    cut_bytes=attr_read(attr_init("cutBytes",128));
    cs_in=pin_init("MCU_CS",INPUT_PULLUP);cs_out=pin_init("SD_CS",OUTPUT_HIGH);
    clk=pin_init("SCK",INPUT);mosi=pin_init("MOSI",INPUT);marker=pin_init("MARK",OUTPUT_LOW);
    pin_watch_config_t c={.edge=BOTH,.pin_change=cs_changed},s={.edge=RISING,.pin_change=clock_changed};
    pin_watch(cs_in,&c);pin_watch(clk,&s);
}
