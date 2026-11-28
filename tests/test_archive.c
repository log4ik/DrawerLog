#include "archive.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static archive_entry_t media[64], saved[64];
static bool fail_erase, fail_program, ignore_program;
static unsigned erases;
static void read_entry(void *ctx, unsigned slot, archive_entry_t *e)
{ (void)ctx; assert(slot < 64); *e = media[slot]; }
static bool erase(void *ctx, unsigned page)
{
    (void)ctx; assert(page < 2); ++erases;
    if (fail_erase) return false;
    memset(&media[page * 32], 255, 32 * sizeof(media[0])); return true;
}
static bool program(void *ctx, unsigned slot, unsigned pair, const uint32_t *w)
{
    (void)ctx; assert(slot < 64 && pair < 8);
    if (fail_program) return false;
    if (ignore_program) return true;
    for (unsigned i = 0; i < 2; ++i) {
        assert(media[slot].word[pair * 2 + i] == UINT32_MAX);
        media[slot].word[pair * 2 + i] &= w[i];
    }
    return true;
}
static archive_io_t io = {.read=read_entry, .erase=erase, .program=program};
static drawer_record_t record(uint32_t seq)
{
    return (drawer_record_t){.seq=seq, .ms=seq*100, .flags=EV_OPEN|EV_SHOCK,
        .open=true, .input={.adc=900, .adc_valid=true, .imu_valid=true,
        .imu={.ax=-2000,.az=1000,.temperature=2401}}};
}
static void drain(archive_t *a)
{ unsigned steps=0; while (archive_step(a)) assert(++steps < 50); }
static void load(archive_t *a, drawer_t *d)
{ drawer_init(d,0); archive_open(a,io,d); }
int main(void)
{
    archive_t a; drawer_t d;
    memset(media,255,sizeof(media)); load(&a,&d);
    assert(d.count==0 && a.boot==1 && a.erase_pending);
    for (unsigned seq=1; seq<=100; ++seq) {
        drawer_record_t r=record(seq); assert(archive_enqueue(&a,&r)); drain(&a);
        assert(a.committed==seq && !a.failed);
    }
    load(&a,&d); assert(d.count==32 && d.sequence==100 && a.boot==2);
    for(unsigned i=0;i<32;++i) {
        const drawer_record_t *r=drawer_record(&d,i);
        assert(r->seq==69+i && r->input.imu.ax==-2000 && r->input.adc==900 && r->open && r->boot==1);
    }
    memcpy(saved,media,sizeof(saved));
    /* Reset at every doubleword boundary, including before commit and after. */
    for(unsigned cut=0;cut<=8;++cut) {
        memcpy(media,saved,sizeof(media)); load(&a,&d);
        drawer_record_t r=record(101); assert(archive_enqueue(&a,&r));
        for(unsigned i=0;i<cut;++i) assert(archive_step(&a));
        load(&a,&d); assert(d.sequence==(cut==8?101U:100U));
        r=record(d.sequence+1); assert(archive_enqueue(&a,&r)); drain(&a);
        assert(!a.failed); load(&a,&d); assert(d.sequence==r.seq);
    }
    /* Arbitrary torn bits in the final pair must fail CRC or commit validation. */
    for(unsigned bit=0;bit<64;++bit) {
        memcpy(media,saved,sizeof(media)); load(&a,&d);
        drawer_record_t r=record(101); assert(archive_enqueue(&a,&r)); drain(&a);
        unsigned slot=(a.slot+63)%64;
        media[slot].word[14+bit/32] ^= 1U<<(bit%32);
        load(&a,&d); assert(d.sequence==100 && a.rejected>=1);
    }
    /* Rollover erase must retain the previous complete page after reset. */
    memset(media,255,sizeof(media)); load(&a,&d);
    for(unsigned seq=1;seq<=32;++seq) { drawer_record_t r=record(seq); assert(archive_enqueue(&a,&r)); drain(&a); }
    drawer_record_t r=record(33); assert(archive_enqueue(&a,&r));
    assert(archive_step(&a)); load(&a,&d); assert(d.sequence==32 && d.count==32);
    for(unsigned i=0;i<4;++i) { r=record(33+i); assert(archive_enqueue(&a,&r)); }
    assert(!archive_enqueue(&a,&r) && a.lost==1); drain(&a); assert(a.committed==4);
    load(&a,&d); r=record(37); assert(archive_enqueue(&a,&r));
    fail_program=true; assert(archive_step(&a) && a.failed && a.errors==1); fail_program=false;
    load(&a,&d); assert(archive_enqueue(&a,&r)); ignore_program=true; drain(&a);
    assert(a.failed && a.errors==1); ignore_program=false;
    memset(media,255,sizeof(media)); load(&a,&d); assert(archive_enqueue(&a,&r));
    fail_erase=true; assert(archive_step(&a) && a.failed); fail_erase=false;
    assert(!archive_enqueue(&a,&r));
    printf("PASS archive: 100 appends; 9 reset boundaries; 64 corruptions; rollover; queue; erase/program/readback failures; erases=%u\n",erases);
    return 0;
}
