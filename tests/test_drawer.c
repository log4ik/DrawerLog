#include "drawer.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "captured_vector.h"

static unsigned passed;
#define RUN(test) do { test(); ++passed; puts("PASS " #test); } while (0)
static drawer_input_t normal(void)
{
    return (drawer_input_t){.imu_fresh=true,.adc_fresh=true,.imu_valid=true,.adc_valid=true,
        .adc=3000,.imu={.az=1000},.error=BUS_OK};
}
static void units_and_signed_data(void)
{
    uint8_t bytes[14] = {0x40,0, 0xC0,0, 0x80,0, 0xFE,0xAC, 0,0x83, 0xFF,0x7D, 0x80,0};
    mpu_sample_t s; mpu_decode(bytes,&s);
    assert(s.ax==1000 && s.ay==-1000 && s.az==-2000);
    assert(s.temperature==3553 && s.gx==1000 && s.gy==-1000 && s.gz==-250137);
    assert(drawer_millivolts(0)==0 && drawer_millivolts(4095)==3300);
}
static void contact_and_bounce(void)
{
    drawer_t d; drawer_init(&d,0);
    assert(!drawer_step(&d,1,true,0));
    assert(!drawer_step(&d,20,false,0));
    assert(!drawer_step(&d,30,true,0));
    assert(!drawer_step(&d,69,true,0));
    assert(drawer_step(&d,70,true,0)==EV_OPEN);
    assert(d.open && !d.light);
    assert(!drawer_step(&d,71,true,0));
    assert(!drawer_step(&d,80,false,0));
    assert(drawer_step(&d,120,false,0)==EV_CLOSE);
}
static void light_hysteresis_and_contact_independence(void)
{
    drawer_t d; drawer_init(&d,0);drawer_input_t in=normal();
    assert(!drawer_step(&d,0,false,&in));
    in.adc=1200;assert(drawer_step(&d,100,false,&in)==EV_LIGHT_ON);
    assert(!d.open && d.light);
    in.adc=1500;assert(!drawer_step(&d,200,false,&in));
    in.adc=1800;assert(drawer_step(&d,300,false,&in)==EV_LIGHT_OFF);
    assert(!d.open && !d.light);
}
static void simultaneous_events(void)
{
    drawer_t d;drawer_init(&d,0);drawer_input_t in=normal();
    drawer_step(&d,0,true,0);in.adc=1000;in.imu.az=1600;
    assert(drawer_step(&d,40,true,&in)==(EV_OPEN|EV_LIGHT_ON|EV_SHOCK));
    const drawer_record_t *r=drawer_record(&d,0);
    assert(r->flags==(EV_OPEN|EV_LIGHT_ON|EV_SHOCK) && r->open && r->light && r->ms==40 && r->seq==1);
}
static void shock_rearm_and_cooldown(void)
{
    drawer_t d;drawer_init(&d,0);drawer_input_t in=normal();
    in.imu.az=1499;assert(!drawer_step(&d,0,false,&in));
    in.imu.az=1500;assert(drawer_step(&d,1,false,&in)==EV_SHOCK);
    assert(!drawer_step(&d,600,false,&in));
    in.imu.az=1200;drawer_step(&d,601,false,&in);
    in.imu.az=1700;assert(drawer_step(&d,602,false,&in)==EV_SHOCK);
    in.imu.az=1000;drawer_step(&d,603,false,&in);
    in.imu.az=1700;assert(!drawer_step(&d,1000,false,&in));
    assert(drawer_step(&d,1102,false,&in)==EV_SHOCK);
}
static void tilt_dwell_hysteresis_and_dynamic_guard(void)
{
    drawer_t d;drawer_init(&d,0);drawer_input_t in=normal();
    in.imu.ax=600;in.imu.az=800;
    assert(!drawer_step(&d,0,false,&in));assert(!drawer_step(&d,299,false,&in));
    assert(drawer_step(&d,300,false,&in)==EV_TILT);
    assert(!drawer_step(&d,400,false,&in));
    in.imu.ax=400;in.imu.az=920;assert(!drawer_step(&d,500,false,&in));
    in.imu.ax=0;in.imu.az=940;assert(drawer_step(&d,600,false,&in)==EV_LEVEL);
    in.imu.az=0;assert(!drawer_step(&d,700,false,&in));
    in.imu.ax=600;in.imu.az=800;drawer_step(&d,800,false,&in);
    in.imu.ax=1300;drawer_step(&d,1000,false,&in);
    in.imu.ax=600;assert(!drawer_step(&d,1100,false,&in));
    assert(!drawer_step(&d,1399,false,&in));assert(drawer_step(&d,1400,false,&in)==EV_TILT);
}
static void errors_recovery_and_no_stale_shock(void)
{
    drawer_t d;drawer_init(&d,0);drawer_input_t in=normal();
    in.imu.ax=600;in.imu.az=800;drawer_step(&d,0,false,&in);
    in.imu_valid=false;in.adc_valid=false;in.imu.az=1900;in.error=BUS_NACK;
    assert(drawer_step(&d,100,false,&in)==(EV_MPU_ERROR|EV_ADC_ERROR));
    assert(!drawer_step(&d,200,false,&in));
    assert(!d.latest.imu_valid && !d.latest.adc_valid && !d.tilt_pending);
    in=normal();assert(drawer_step(&d,300,false,&in)==(EV_MPU_RECOVER|EV_ADC_RECOVER));
    assert(d.latest.imu_valid && d.latest.adc_valid);
    in.imu_fresh=false;in.adc_fresh=false;in.adc=0;in.imu.az=1900;
    assert(!drawer_step(&d,400,false,&in));
}
static void journal_wrap_and_timer_overflow(void)
{
    drawer_t d;drawer_init(&d,UINT32_MAX-20U);
    drawer_step(&d,UINT32_MAX-20U,true,0);
    assert(!drawer_step(&d,18,true,0));assert(drawer_step(&d,19,true,0)==EV_OPEN);
    for(unsigned i=0;i<40;++i){bool low=i%2!=0;drawer_step(&d,100+i*100,low,0);drawer_step(&d,140+i*100,low,0);}
    assert(d.count==32 && d.sequence==41);
    assert(drawer_record(&d,0)->seq==10 && drawer_record(&d,31)->seq==41);
    assert(drawer_record(&d,32)==0);
    drawer_init(&d,0);assert(drawer_record(&d,0)==0);
    drawer_input_t in=normal();in.imu.az=1500;drawer_step(&d,UINT32_MAX-100,false,&in);
    in.imu.az=1000;drawer_step(&d,UINT32_MAX-50,false,&in);
    in.imu.az=1500;assert(!drawer_step(&d,398,false,&in));assert(drawer_step(&d,399,false,&in)==EV_SHOCK);
}

typedef struct {
    uint8_t regs[64],values[64],addresses[64];
    uint32_t times[64],now;
    unsigned count,cancels;
    uint8_t id,data[14];
    bus_status_t start_status,poll_status;
} fake_t;
static bus_status_t fake_start(void *ctx,uint8_t addr,uint8_t reg,uint8_t *data,size_t n,bool write)
{
    fake_t *f=ctx;unsigned i=f->count++;assert(i<64);
    f->regs[i]=reg;f->values[i]=data[0];f->addresses[i]=addr;f->times[i]=f->now;
    if(!write){if(reg==0x75)data[0]=f->id;else{assert(reg==0x3B && n==14);memcpy(data,f->data,n);}}
    return f->start_status;
}
static bus_status_t fake_poll(void *ctx){return ((fake_t*)ctx)->poll_status;}
static void fake_cancel(void *ctx){++((fake_t*)ctx)->cancels;}
static void setup(mpu6050_t *d,fake_t *f,uint32_t now)
{
    memset(f,0,sizeof(*f));f->id=0x68;f->data[4]=0x40;
    mpu_init(d,(sensor_bus_t){f,fake_start,fake_poll,fake_cancel},now);
}
static bool step(mpu6050_t *d,fake_t *f,uint32_t now){f->now=now;return mpu_step(d,now);}
static void bring_online(mpu6050_t *d,fake_t *f)
{
    for(uint32_t t=0;t<100 && !d->online;++t)step(d,f,t);
    assert(d->online);
}
static void driver_sequence_and_diagnostics(void)
{
    mpu6050_t d;fake_t f;setup(&d,&f,0);
    assert(!mpu_diagnostic(&d,0x69));bring_online(&d,&f);
    const uint8_t regs[]={0x75,0x6B,0x1A,0x19,0x1B,0x1C,0x3B};
    assert(f.count==7 && !memcmp(regs,f.regs,7));
    assert(f.values[1]==1 && f.values[2]==3 && f.values[3]==9 && f.values[4]==0 && f.values[5]==0);
    assert(f.times[2]-f.times[1]>=50 && d.sample.az==1000);
    assert(mpu_diagnostic(&d,0x69));assert(!mpu_diagnostic(&d,0x68));
    step(&d,&f,200);assert(!mpu_diagnostic(&d,0x68));f.poll_status=BUS_NACK;step(&d,&f,201);
    assert(d.diagnostic_ready && d.diagnostic_status==BUS_NACK && d.online && f.addresses[7]==0x69);
    f.poll_status=BUS_OK;assert(mpu_diagnostic(&d,0x68));step(&d,&f,202);step(&d,&f,203);
    assert(d.diagnostic_ready && d.diagnostic_status==BUS_OK && d.data[0]==0x68);
    step(&d,&f,204);assert(step(&d,&f,205));assert(d.sample.az==1000 && f.addresses[9]==0x68);
}
static void driver_id_nack_timeout_and_retry(void)
{
    mpu6050_t d;fake_t f;setup(&d,&f,0);f.id=0x12;step(&d,&f,0);
    assert(step(&d,&f,1) && d.status==BUS_ID && !d.online);
    assert(!step(&d,&f,1000) && f.count==1);
    f.id=0x68;step(&d,&f,1001);f.poll_status=BUS_NACK;
    assert(step(&d,&f,1002) && d.status==BUS_NACK);
    setup(&d,&f,UINT32_MAX-10U);step(&d,&f,UINT32_MAX-10U);f.poll_status=BUS_BUSY;
    assert(!step(&d,&f,188));assert(step(&d,&f,189) && d.status==BUS_TIMEOUT && f.cancels==1);
    setup(&d,&f,0);f.start_status=BUS_ERROR;
    assert(step(&d,&f,0) && d.status==BUS_ERROR);
    setup(&d,&f,0);f.start_status=BUS_BUSY;
    assert(step(&d,&f,0) && d.status==BUS_BUSY);
    setup(&d,&f,0);bring_online(&d,&f);
    step(&d,&f,200);f.poll_status=BUS_TIMEOUT;
    assert(step(&d,&f,201) && d.status==BUS_TIMEOUT && !d.online);
    f.poll_status=BUS_OK;
    for(uint32_t t=1201;t<1300 && !d.online;++t)step(&d,&f,t);
    assert(d.online);
}
static void captured_i2c_bytes_match_uart(void)
{
    mpu6050_t d; fake_t f; setup(&d,&f,0);
    memcpy(f.data,captured_bytes,sizeof(captured_bytes));
    bring_online(&d,&f);
    assert(d.sample.ax==0 && d.sample.ay==0 && d.sample.az==1000);
    assert(d.sample.gx==0 && d.sample.gy==0 && d.sample.gz==0);
    assert(d.sample.temperature==2401);
}
int main(void)
{
    RUN(units_and_signed_data);RUN(contact_and_bounce);RUN(light_hysteresis_and_contact_independence);
    RUN(simultaneous_events);RUN(shock_rearm_and_cooldown);RUN(tilt_dwell_hysteresis_and_dynamic_guard);
    RUN(errors_recovery_and_no_stale_shock);RUN(journal_wrap_and_timer_overflow);
    RUN(driver_sequence_and_diagnostics);RUN(driver_id_nack_timeout_and_retry);
    RUN(captured_i2c_bytes_match_uart);
    printf("PASS total=%u\n",passed);return 0;
}
