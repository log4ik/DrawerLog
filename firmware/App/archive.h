#ifndef DRAWERLOG_ARCHIVE_H
#define DRAWERLOG_ARCHIVE_H
#include "drawer.h"
#include <stddef.h>

/* Two 2 KiB pages, 32 independently committed 64-byte records per page.
 * All words are canonical little-endian on the supported STM32 and test hosts. */
typedef struct { uint32_t word[16]; } archive_entry_t;
typedef struct {
    void *context;
    void (*read)(void *, unsigned slot, archive_entry_t *);
    bool (*erase)(void *, unsigned page);
    bool (*program)(void *, unsigned slot, unsigned pair, const uint32_t *);
} archive_io_t;
typedef struct {
    archive_io_t io;
    archive_entry_t queue[4];
    unsigned head, count, slot, pair;
    uint32_t last_seq, boot, committed, rejected, errors, lost;
    bool erase_pending, failed;
} archive_t;
uint32_t archive_crc(const archive_entry_t *entry);
void archive_unpack(const archive_entry_t *e, drawer_record_t *r);
bool archive_valid(const archive_entry_t *entry);
void archive_open(archive_t *a, archive_io_t io, drawer_t *drawer);
bool archive_enqueue(archive_t *a, const drawer_record_t *record);
bool archive_step(archive_t *a);
#endif
