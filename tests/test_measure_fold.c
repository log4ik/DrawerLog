#include "measure_fold.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    assert(measure_fold_delta(100,200,0)==100);
    assert(measure_fold_delta(65000,464,1)==1000);
    assert(measure_fold_delta(1000,4392,200)==200000);
    assert(measure_fold_delta(1000,35000,34)==34000);
    puts("PASS timer fold: normal, wrap, multiple wraps, nearest boundary");
}
