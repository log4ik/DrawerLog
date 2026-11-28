#ifndef DRAWERLOG_STORAGE_RING_H
#define DRAWERLOG_STORAGE_RING_H
#include "drawer.h"

/* Single-core, single producer/consumer. Each aligned index has one writer.
 * The consumer borrows a slot until canonical packing finishes. */
typedef struct {
    drawer_record_t records[4];
    volatile uint32_t write, read;
} storage_ring_t;

static inline void storage_ring_fence(void)
{
#if defined(__arm__) || defined(__thumb__)
    __asm volatile ("dmb" ::: "memory");
#else
    __asm volatile ("" ::: "memory");
#endif
}
static inline bool storage_ring_publish(storage_ring_t *ring, const drawer_record_t *record)
{
    uint32_t write = ring->write, read = ring->read;
    storage_ring_fence();
    if ((uint32_t)(write - read) >= 4U) return false;
    ring->records[write & 3U] = *record;
    storage_ring_fence();
    ring->write = write + 1U;
    return true;
}
static inline const drawer_record_t *storage_ring_peek(storage_ring_t *ring)
{
    uint32_t read = ring->read, write = ring->write;
    storage_ring_fence();
    return read == write ? 0 : &ring->records[read & 3U];
}
static inline void storage_ring_release(storage_ring_t *ring)
{
    storage_ring_fence();
    ++ring->read;
}
#endif
