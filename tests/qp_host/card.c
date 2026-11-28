#include "sd_stream.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t media[64][512], packet[6], response[520];
static unsigned used, read_at, read_end, slot, write_at, write_phase;
static bool selected, enabled, write_bad;
static const char *image;
static unsigned cut_byte;
void card_open(const char *path) {
    image = path;
    memset(media, 0xff, sizeof(media));
    FILE *f = fopen(path, "rb");
    if (f) {
        assert(fread(media, 1, sizeof(media), f) == sizeof(media));
        fclose(f);
    }
    char const *cut = getenv("POWER_CUT_BYTE");
    cut_byte = cut ? (unsigned)strtoul(cut, NULL, 10) : 0;
    write_bad = getenv("BAD_READBACK") != NULL;
}
static void persist(void) {
    FILE *f = fopen(image, "wb");
    assert(f);
    assert(fwrite(media, 1, sizeof(media), f) == sizeof(media));
    fclose(f);
}
static void select_card(bool active) {
    selected = active;
    used = read_at = read_end = write_at = write_phase = 0;
}
static void reply(uint8_t b) {
    assert(read_end < sizeof(response));
    response[read_end++] = b;
}
static void decode(void) {
    uint32_t arg = ((uint32_t)packet[1] << 24) | ((uint32_t)packet[2] << 16) |
                   ((unsigned)packet[3] << 8) | packet[4];
    switch (packet[0] & 63) {
    case 0:
        reply(1);
        break;
    case 8:
        reply(1);
        reply(0);
        reply(0);
        reply(1);
        reply(0xaa);
        break;
    case 55:
        reply(1);
        break;
    case 41:
        enabled = true;
        reply(0);
        break;
    case 58:
        reply(0);
        reply(0x40);
        reply(0);
        reply(0);
        reply(0);
        break;
    case 17:
        assert(enabled && arg < 64);
        reply(0);
        reply(0xfe);
        for (unsigned i = 0; i < 512; ++i)
            reply(media[arg][i]);
        reply(0xff);
        reply(0xff);
        break;
    case 24:
        assert(enabled && arg < 64);
        slot = arg;
        reply(0);
        write_phase = 1;
        break;
    default:
        assert(!"unexpected SPI command");
    }
}
static bool transfer(uint8_t tx, uint8_t *rx) {
    *rx = 0xff;
    if (!selected)
        return true;
    if (read_at < read_end) {
        *rx = response[read_at++];
        return true;
    }
    if (write_phase == 1) {
        if (tx == 0xfe)
            write_phase = 2;
        return true;
    }
    if (write_phase == 2) {
        if (write_at < 512)
            media[slot][write_at] = tx;
        ++write_at;
        if (cut_byte && write_at == cut_byte && media[slot][0] != 0xff) {
            persist();
            fflush(NULL);
            _Exit(86); /* controlled power loss in this file-backed card model */
        }
        if (write_at == 514) {
            if (write_bad && media[slot][0] != 0xff)
                media[slot][16] ^= 0x80;
            persist();
            write_phase = 0;
            read_at = read_end = 0;
            reply(5);
            reply(0);
            reply(0xff);
        }
        return true;
    }
    if (!used && (tx & 0xc0) != 0x40)
        return true;
    packet[used++] = tx;
    if (used == 6) {
        read_at = read_end = used = 0;
        decode();
    }
    return true;
}
/* Model a sector that completes independently, then reports completion
 * on a subsequent call, as the IRQ-backed board transport does. */
static bool sector(bool write, archive_entry_t *entry) {
    static bool done;
    if (done) {
        done = false;
        return true;
    }
    uint8_t *data = (uint8_t *)entry;
    for (unsigned i = 0; i < 512; ++i) {
        uint8_t rx;
        transfer(write && i < sizeof(*entry) ? data[i] : 0xff, &rx);
        if (!write && i < sizeof(*entry))
            data[i] = rx;
    }
    done = true;
    return false;
}
static void fast(void) {}
void sd_board_init(sd_stream_t *s) {
    s->select = select_card;
    s->byte = transfer;
    s->fast = fast;
    s->sector = sector;
}
