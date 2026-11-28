#include "measure_anchor.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    const uint32_t boundaries[] = {0,1,65535,65536,65537,200000,3600000000U,UINT32_MAX-1,UINT32_MAX};
    for (unsigned i=0; i<sizeof(boundaries)/sizeof(boundaries[0]); ++i) {
        for (int error=-32767; error<=32767; error+=257) {
            uint32_t actual=boundaries[i];
            assert(measure_anchor(actual+(uint32_t)error,(uint16_t)actual)==actual);
        }
    }
    uint32_t state=0x44524157;
    for (unsigned i=0; i<200000; ++i) {
        state=state*1664525U+1013904223U;
        uint32_t actual=state;
        int error=(int)(state%2001)-1000;
        assert(measure_anchor(actual+(uint32_t)error,(uint16_t)actual)==actual);
    }
    puts("PASS absolute timer phase: wraps, multi-wrap pauses, 32-bit rollover, coarse-clock error bounds");
}
