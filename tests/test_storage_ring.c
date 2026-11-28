#include "storage_ring.h"
#include "archive.h"
#include <assert.h>
#include <stdio.h>

static drawer_record_t record(uint32_t seq)
{
    drawer_record_t r = {.seq=seq, .ms=seq*37U, .flags=EV_OPEN, .boot=3};
    r.input.adc=(uint16_t)(seq&4095U);r.input.imu.ax=(int32_t)seq;
    return r;
}
static void borrowed_slot_survives_producer_wrap(void)
{
    storage_ring_t ring={0};archive_t archive={0};
    drawer_record_t r=record(1);assert(storage_ring_publish(&ring,&r));
    const drawer_record_t *borrowed=storage_ring_peek(&ring);
    for(unsigned i=2;i<=4;++i){r=record(i);assert(storage_ring_publish(&ring,&r));}
    r=record(5);assert(!storage_ring_publish(&ring,&r));
    assert(borrowed->seq==1 && borrowed->ms==37 && borrowed->input.imu.ax==1);
    assert(archive_enqueue(&archive,borrowed));
    storage_ring_release(&ring);
    assert(storage_ring_publish(&ring,&r));
    /* The physical ring cell now holds5; the canonical copy must still hold1. */
    assert(borrowed->seq==5 && archive.queue[0].word[1]==1);
    assert(archive.queue[0].word[2]==37 && archive_valid(&archive.queue[0]));
}
static void ordered_bursts_and_index_rollover(void)
{
    storage_ring_t ring={0};ring.write=ring.read=UINT32_MAX-2U;
    uint32_t next=1,expected=1;unsigned rejected=0;
    while(expected<=30000U){
        unsigned burst=1U+(next%7U);
        for(unsigned i=0;i<burst && next<=30000U;++i){
            drawer_record_t r=record(next);
            if(storage_ring_publish(&ring,&r))++next;else ++rejected;
        }
        unsigned take=1U+(expected%3U);
        while(take--){
            const drawer_record_t *r=storage_ring_peek(&ring);
            if(!r)break;
            assert(r->seq==expected && r->ms==expected*37U);
            assert(r->input.adc==(expected&4095U) && r->input.imu.ax==(int32_t)expected);
            storage_ring_release(&ring);++expected;
        }
    }
    assert(rejected>0 && !storage_ring_peek(&ring) && ring.read==ring.write);
}
int main(void)
{
    borrowed_slot_survives_producer_wrap();ordered_bursts_and_index_rollover();
    puts("PASS storage ring: borrowed-slot ownership, canonical copy,30000records,full bursts,uint32 rollover");
    return 0;
}
