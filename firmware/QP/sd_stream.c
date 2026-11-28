#include "sd_stream.h"
#include <string.h>

enum { CLOCKS, GAP, SELECT, PACKET, RESPONSE, TRAILER, TOKEN, DATA, CRC, ACCEPT, BUSY, END };
static void command(sd_stream_t *s, unsigned code, uint32_t arg) {
    s->command = code;
    s->argument = arg;
    s->index = 0;
    s->phase = GAP;
    s->select(false);
}
void sd_begin(sd_stream_t *s, sd_operation_t op, unsigned slot, uint32_t now) {
    s->started = now;
    s->operation = op;
    s->slot = slot;
    if (op == SD_INIT) {
        s->select(false);
        s->phase = CLOCKS;
        s->index = 0;
    } else {
        command(s, op == SD_READ ? 17U : 24U, s->high_capacity ? slot : slot * 512U);
    }
}
static uint8_t outgoing(const sd_stream_t *s) {
    if (s->phase == PACKET) {
        if (!s->index)
            return (uint8_t)(0x40U | s->command);
        if (s->index <= 4)
            return (uint8_t)(s->argument >> (8U * (4U - s->index)));
        return s->command == 0 ? 0x95 : s->command == 8 ? 0x87 : 1;
    }
    if (s->operation == SD_WRITE) {
        if (s->phase == TOKEN)
            return 0xfe;
        if (s->phase == DATA && s->index < sizeof(s->entry))
            return ((const uint8_t *)&s->entry)[s->index];
    }
    return 0xff;
}
static sd_result_t response(sd_stream_t *s, uint8_t r) {
    if (r & 0x80U)
        return SD_MORE;
    s->index = 0;
    switch (s->command) {
    case 0:
        if (r != 1)
            return SD_FAILED;
        command(s, 8, 0x1aa);
        break;
    case 8:
        if (r != 1)
            return SD_FAILED;
        s->phase = TRAILER;
        break;
    case 55:
        if (r > 1)
            return SD_FAILED;
        command(s, 41, 0x40000000);
        break;
    case 41:
        if (r > 1)
            return SD_FAILED;
        command(s, r ? 55 : 58, 0);
        break;
    case 58:
        if (r)
            return SD_FAILED;
        s->phase = TRAILER;
        break;
    default:
        if (r)
            return SD_FAILED;
        s->phase = TOKEN;
        break;
    }
    return SD_MORE;
}
static sd_result_t advance(sd_stream_t *s, uint8_t r) {
    switch (s->phase) {
    case CLOCKS:
        if (++s->index == 10)
            command(s, 0, 0);
        break;
    case GAP:
        s->select(true);
        s->phase = SELECT;
        break;
    case SELECT:
        s->phase = PACKET;
        break;
    case PACKET:
        if (++s->index == 6)
            s->phase = RESPONSE;
        break;
    case RESPONSE:
        return response(s, r);
    case TRAILER:
        if (s->command == 58 && !s->index)
            s->high_capacity = (r & 0x40U) != 0;
        if (s->command == 8 && ((s->index == 2 && r != 1) || (s->index == 3 && r != 0xaa)))
            return SD_FAILED;
        if (++s->index == 4) {
            if (s->command == 8)
                command(s, 55, 0);
            else {
                s->select(false);
                s->phase = END;
            }
        }
        break;
    case TOKEN:
        if (s->operation == SD_READ && r == 0xff)
            break;
        if (s->operation == SD_READ && r != 0xfe)
            return SD_FAILED;
        s->phase = DATA;
        s->index = 0;
        break;
    case DATA:
        if (s->operation == SD_READ && s->index < sizeof(s->entry))
            ((uint8_t *)&s->entry)[s->index] = r;
        if (++s->index == 512) {
            s->phase = CRC;
            s->index = 0;
        }
        break;
    case CRC:
        if (++s->index == 2) {
            if (s->operation == SD_WRITE)
                s->phase = ACCEPT;
            else {
                s->select(false);
                s->phase = END;
            }
        }
        break;
    case ACCEPT:
        if ((r & 31U) != 5U)
            return SD_FAILED;
        s->phase = BUSY;
        break;
    case BUSY:
        if (r == 0xff) {
            s->select(false);
            s->phase = END;
        }
        break;
    case END:
        if (s->operation == SD_INIT)
            s->fast();
        return SD_DONE;
    }
    return SD_MORE;
}
sd_result_t sd_pump(sd_stream_t *s, uint32_t now) {
    if (now - s->started >= (s->operation == SD_INIT ? 2000U : 500U)) {
        s->select(false);
        return SD_FAILED;
    }
    for (unsigned n = 0; n < 16; ++n) {
        if (s->phase == DATA && s->sector) {
            if (!s->sector(s->operation == SD_WRITE, &s->entry))
                return SD_MORE;
            s->phase = CRC;
            s->index = 0;
        }
        uint8_t rx;
        if (!s->byte(outgoing(s), &rx))
            return SD_MORE;
        sd_result_t r = advance(s, rx);
        if (r == SD_FAILED)
            s->select(false);
        if (r != SD_MORE)
            return r;
    }
    return SD_MORE;
}
