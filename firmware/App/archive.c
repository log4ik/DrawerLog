#include "archive.h"
#include <string.h>

#define ENTRY_TAG 0x334c5244U
#define ENTRY_COMMIT 0x434f4d33U
uint32_t archive_crc(const archive_entry_t *e)
{
    uint32_t crc = UINT32_MAX;
    for (unsigned w = 0; w < 14; ++w) {
        uint32_t value = e->word[w];
        for (unsigned byte = 0; byte < 4; ++byte) {
            crc ^= value & 255U; value >>= 8;
            for (unsigned bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320U : 0U);
        }
    }
    return crc ^ UINT32_MAX;
}
bool archive_valid(const archive_entry_t *e)
{
    return e->word[0] == ENTRY_TAG && e->word[15] == ENTRY_COMMIT &&
        e->word[14] == archive_crc(e);
}
static bool newer(uint32_t x, uint32_t y) { return (int32_t)(x - y) > 0; }
void archive_unpack(const archive_entry_t *e, drawer_record_t *r)
{
    memset(r, 0, sizeof(*r));
    r->seq = e->word[1]; r->ms = e->word[2]; r->flags = e->word[3];
    r->boot = e->word[12];
    uint32_t state = e->word[4];
    r->input.adc = state & 4095U; r->open = (state >> 12) & 1U;
    r->light = (state >> 13) & 1U; r->input.adc_valid = (state >> 14) & 1U;
    r->input.imu_valid = (state >> 15) & 1U;
    r->input.error = (bus_status_t)(state >> 16);
    r->input.imu = (mpu_sample_t){(int32_t)e->word[5], (int32_t)e->word[6],
        (int32_t)e->word[7], (int32_t)e->word[8], (int32_t)e->word[9],
        (int32_t)e->word[10], (int32_t)e->word[11]};
}
void archive_open(archive_t *a, archive_io_t io, drawer_t *d)
{
    memset(a, 0, sizeof(*a)); a->io = io;
    archive_entry_t entry;
    bool found = false;
    unsigned newest_slot = 0;
    for (unsigned slot = 0; slot < 64; ++slot) {
        io.read(io.context, slot, &entry);
        if (!archive_valid(&entry)) {
            if (entry.word[0] != UINT32_MAX) ++a->rejected;
            continue;
        }
        if (!found || newer(entry.word[1], a->last_seq)) {
            found = true; a->last_seq = entry.word[1];
            newest_slot = slot; a->boot = entry.word[12];
        }
    }
    /* Recover only the last 32 sequence positions. Torn slots remain consumed. */
    if (found) {
        bool present[32] = {false};
        for (unsigned slot = 0; slot < 64; ++slot) {
            io.read(io.context, slot, &entry);
            uint32_t distance = a->last_seq - entry.word[1];
            if (archive_valid(&entry) && distance < 32U && !present[31U - distance]) {
                unsigned pos = 31U - distance;
                archive_unpack(&entry, &d->journal[pos]);
                present[pos] = true;
            }
        }
        for (unsigned pos = 0; pos < 32; ++pos) {
            if (present[pos]) d->journal[d->count++] = d->journal[pos];
        }
        d->head = d->count % 32U;
        d->sequence = a->last_seq;
        a->slot = newest_slot + 1U;
        /* Skip every non-erased slot, including an interrupted first pair. */
        while (a->slot % 32U) {
            io.read(io.context, a->slot, &entry);
            bool blank = true;
            for (unsigned w = 0; w < 16; ++w) blank &= entry.word[w] == UINT32_MAX;
            if (blank) break;
            ++a->slot;
        }
    }
    ++a->boot;
    a->slot %= 64U;
    a->erase_pending = a->slot % 32U == 0;
}
bool archive_enqueue(archive_t *a, const drawer_record_t *r)
{
    if (a->failed || a->count == 4) { ++a->lost; return false; }
    archive_entry_t *e = &a->queue[(a->head + a->count) % 4U];
    memset(e, 0, sizeof(*e));
    e->word[0] = ENTRY_TAG; e->word[1] = r->seq; e->word[2] = r->ms;
    e->word[3] = r->flags;
    e->word[4] = r->input.adc | ((uint32_t)r->open << 12) |
        ((uint32_t)r->light << 13) | ((uint32_t)r->input.adc_valid << 14) |
        ((uint32_t)r->input.imu_valid << 15) | ((uint32_t)r->input.error << 16);
    e->word[5] = (uint32_t)r->input.imu.ax; e->word[6] = (uint32_t)r->input.imu.ay;
    e->word[7] = (uint32_t)r->input.imu.az; e->word[8] = (uint32_t)r->input.imu.gx;
    e->word[9] = (uint32_t)r->input.imu.gy; e->word[10] = (uint32_t)r->input.imu.gz;
    e->word[11] = (uint32_t)r->input.imu.temperature; e->word[12] = a->boot;
    e->word[14] = archive_crc(e); e->word[15] = ENTRY_COMMIT;
    ++a->count; return true;
}
bool archive_step(archive_t *a)
{
    if (a->failed || !a->count) return false;
    bool ok;
    if (a->erase_pending) {
        ok = a->io.erase(a->io.context, a->slot / 32U);
        a->erase_pending = false;
    } else {
        archive_entry_t *e = &a->queue[a->head];
        ok = a->io.program(a->io.context, a->slot, a->pair, &e->word[a->pair * 2U]);
        if (ok && ++a->pair == 8) {
            archive_entry_t check; a->io.read(a->io.context, a->slot, &check);
            ok = !memcmp(e, &check, sizeof(check)) && archive_valid(&check);
            if (ok) {
                a->last_seq = e->word[1]; ++a->committed;
                a->head = (a->head + 1U) % 4U; --a->count; a->pair = 0;
                a->slot = (a->slot + 1U) % 64U;
                a->erase_pending = a->slot % 32U == 0;
            }
        }
    }
    if (!ok) { a->failed = true; ++a->errors; }
    return true;
}
