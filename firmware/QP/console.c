#include "product.h"
#include <stdio.h>
#include <string.h>

typedef struct {
    QActive super;
    char ring[768], line[320], keyword[8];
    unsigned head, tail, inflight, stats, os, health, keyword_len;
    uint32_t dropped, commands, command_max, stored, errors, lost, first_adc, first_imu, events,
        acknowledgements, event_lost, durable_max;
    bool probe_busy, mounted, dump_begin, dump_wait, dump_next, selftest;
} Terminal;
static Terminal terminal;
QActive *const Console = &terminal.super;
static QState service(Terminal *me, QEvt const *e);
static QState idle(Terminal *me, QEvt const *e);
static QState dumping(Terminal *me, QEvt const *e);
static unsigned space(Terminal *me) {
    return (me->tail + sizeof(me->ring) - me->head - 1U) % sizeof(me->ring);
}
static void send_text(Terminal *me, const char *s) {
    size_t len = strlen(s);
    if (len && len + (me->dump_wait ? sizeof(me->line) : 0U) > space(me)) {
        ++me->dropped;
        if (!strncmp(s, "EVENT ", 6))
            ++me->event_lost;
        return;
    }
    for (unsigned i = 0; i < len; ++i) {
        me->ring[me->head] = s[i];
        me->head = (me->head + 1U) % sizeof(me->ring);
    }
    if (!me->inflight && me->tail != me->head) {
        me->inflight = me->tail < me->head ? me->head - me->tail : sizeof(me->ring) - me->tail;
        tx_start(me->ring + me->tail, me->inflight);
    }
}
static void record(Terminal *me, const char *kind, drawer_record_t const *r) {
    static char const *const labels[] = {"OPEN",        "CLOSE",     "LIGHT_ON",   "LIGHT_OFF",
                                         "SHOCK",       "TILT",      "LEVEL",      "MPU_ERROR",
                                         "MPU_RECOVER", "ADC_ERROR", "ADC_RECOVER"};
    char names[108] = "";
    for (unsigned i = 0; i < 11; ++i)
        if (r->flags & (1U << i)) {
            if (names[0])
                strcat(names, "+");
            strcat(names, labels[i]);
        }
    snprintf(me->line, sizeof(me->line),
             "%s seq=%lu boot=%lu ms=%lu flags=0x%03lx events=%s open=%u light=%u adc=%u imu_ok=%u "
             "adc_ok=%u ax=%ld ay=%ld az=%ld err=%u\r\n",
             kind, (unsigned long)r->seq, (unsigned long)r->boot, (unsigned long)r->ms,
             (unsigned long)r->flags, names, r->open, r->light, r->input.adc, r->input.imu_valid,
             r->input.adc_valid, (long)r->input.imu.ax, (long)r->input.imu.ay, (long)r->input.imu.az,
             r->input.error);
    send_text(me, me->line);
}
static void next_line(Terminal *me) {
    if (me->dump_wait || space(me) < sizeof(me->line))
        return;
    if (me->dump_begin) {
        if (space(me) < sizeof(me->line) + 16U)
            return;
        me->dump_begin = false;
        send_text(me, "JOURNAL begin\r\n");
        me->dump_wait = true;
        notice(Contact, DUMP, 0, 0);
    } else if (me->dump_next) {
        me->dump_next = false;
        me->dump_wait = true;
        notice(Contact, DUMP_NEXT, 0, 0);
    } else if (me->health < 5) {
        if (me->health == 0) {
            extern uint32_t drawerlog_heap_bytes(void);
            snprintf(me->line, sizeof(me->line),
                     "HEALTH rx_lost=%lu uart_errors=%lu commands=%lu cmd_max_ms=%lu archive_ok=%lu "
                     "archive_error=%lu archive_lost=%lu pending=%u stack=%lu adc_first_ms=%lu "
                     "imu_first_ms=%lu heap=%lu\r\n",
                     (unsigned long)rx_lost, (unsigned long)uart_errors, (unsigned long)me->commands,
                     (unsigned long)me->command_max, (unsigned long)me->stored,
                     (unsigned long)me->errors, (unsigned long)me->lost,
                     (unsigned)(me->events - me->acknowledgements), (unsigned long)measure_stack(),
                     (unsigned long)me->first_adc, (unsigned long)me->first_imu,
                     (unsigned long)drawerlog_heap_bytes());
        } else if (me->health == 1) {
            snprintf(me->line, sizeof(me->line), "UART_ERRORS callbacks=%lu ore=%lu\r\n",
                     (unsigned long)uart_errors, (unsigned long)uart_ore);
        } else if (me->health == 2) {
            extern void measure_clock_status(uint32_t s[6]);
            uint32_t s[6];
            measure_clock_status(s);
            snprintf(me->line, sizeof(me->line),
                     "CLOCK_BACKWARD n=%lu before=%lu after=%lu coarse_us=%lu phase=%lu ipsr=%lu\r\n",
                     (unsigned long)s[0], (unsigned long)s[1], (unsigned long)s[2], (unsigned long)s[3],
                     (unsigned long)s[4], (unsigned long)s[5]);
        }
        if (me->health == 3)
            load_format(me->line, sizeof(me->line));
        if (me->health == 4)
            snprintf(me->line, sizeof(me->line), "RTOS_LOSS event=%lu storage=%lu tick=%u\r\n",
                     (unsigned long)me->event_lost, (unsigned long)me->lost,
                     (unsigned)DRAWERLOG_TICK_HZ);
        ++me->health;
        send_text(me, me->line);
    } else if (me->stats < 9) {
        stat_format(me->line, sizeof(me->line), me->stats++);
        send_text(me, me->line);
    } else if (me->os < 6) {
        os_format(me->line, sizeof(me->line), me->os++);
        send_text(me, me->line);
    }
}
static QState initial(Terminal *me, void const *par) {
    (void)par;
    me->stats = 9;
    me->os = 6;
    me->health = 5;
    return Q_TRAN(&idle);
}
void console_ctor(void) { QActive_ctor(Console, Q_STATE_CAST(&initial)); }
static QState service(Terminal *me, QEvt const *e) {
    switch (e->sig) {
    case Q_ENTRY_SIG:
        more(Console);
        return Q_HANDLED();
    case SLICE:
        board_enable_uart();
        send_text(me, "DrawerLog lab5 build=" BUILD_ID " mcu=STM32C031C6 storage=SD_SPI uart=115200 "
                      "clock=48000000 timer=TIM14_HAL_absolute_VCD\r\n");
        return Q_HANDLED();
    case TX_DONE:
        me->tail = (me->tail + me->inflight) % sizeof(me->ring);
        me->inflight = 0;
        send_text(me, "");
        next_line(me);
        return Q_HANDLED();
    case ARCHIVE_READY: {
        Notice const *n = (Notice const *)e;
        me->mounted = true;
        snprintf(me->line, sizeof(me->line), "ARCHIVE boot=%lu recovered=%lu rejected=%lu next=%lu\r\n",
                 (unsigned long)n->a, (unsigned long)((n->b >> 8) & 255U), (unsigned long)(n->b >> 16),
                 (unsigned long)(n->b & 255));
        send_text(me, me->line);
        return Q_HANDLED();
    }
    case STORE_OK:
        ++me->acknowledgements;
        ++me->stored;
        if (((Notice const *)e)->b > me->durable_max)
            me->durable_max = ((Notice const *)e)->b;
        return Q_HANDLED();
    case STORE_FAIL:
        if (((Notice const *)e)->a || me->events)
            ++me->acknowledgements;
        if (((Notice const *)e)->b)
            ++me->lost;
        else
            ++me->errors;
        return Q_HANDLED();
    case PROBE_RESULT: {
        me->probe_busy = false;
        Notice const *n = (Notice const *)e;
        snprintf(me->line, sizeof(me->line), "DIAG addr=0x%02lx status=%lu id=0x%02lx\r\n",
                 (unsigned long)n->a, (unsigned long)((n->b >> 8) & 255U), (unsigned long)(n->b & 255));
        send_text(me, me->line);
        return Q_HANDLED();
    }
    case PROBE_LATENCY:
        snprintf(me->line, sizeof(me->line), "BUS_WAIT addr=0x%02lx request_to_done_us=%lu\r\n",
                 (unsigned long)((Notice const *)e)->a, (unsigned long)((Notice const *)e)->b);
        send_text(me, me->line);
        return Q_HANDLED();
    case LOG_RECORD: {
        ++me->events;
        Payload const *m = (Payload const *)e;
        if (m->row.flags & (EV_OPEN | EV_CLOSE)) {
            snprintf(me->line, sizeof(me->line), "REACT seq=%lu edge_us=%lu latency_us=%lu\r\n",
                     (unsigned long)m->row.seq, (unsigned long)m->a, (unsigned long)m->b);
            send_text(me, me->line);
        }
        record(me, "EVENT", &m->row);
        return Q_HANDLED();
    }
    case SNAPSHOT: {
        uint32_t start = measure_us();
        Payload const *m = (Payload const *)e;
        drawer_input_t const *v = &m->row.input;
        me->first_adc = m->a >> 8;
        me->first_imu = m->b;
        if (!me->selftest) {
            snprintf(me->line, sizeof(me->line),
                     "SELFTEST contact=OK adc=%s mpu=%s id=0x%02x error=%u hal_error=0\r\n",
                     v->adc_valid ? "OK" : "FAIL", v->imu_valid ? "OK" : "FAIL", v->imu_valid ? 0x68 : 0,
                     v->error);
            send_text(me, me->line);
            me->selftest = true;
        }
        snprintf(me->line, sizeof(me->line),
                 "STATE ms=%lu open=%u light=%u adc=%u mv=%lu ax=%ld ay=%ld az=%ld gx=%ld gy=%ld gz=%ld "
                 "temp_centi=%ld imu_ok=%u adc_ok=%u count=%u dropped=%lu\r\n",
                 (unsigned long)m->row.ms, m->row.open, m->row.light, v->adc,
                 (unsigned long)drawer_millivolts(v->adc), (long)v->imu.ax, (long)v->imu.ay,
                 (long)v->imu.az, (long)v->imu.gx, (long)v->imu.gy, (long)v->imu.gz,
                 (long)v->imu.temperature, v->imu_valid, v->adc_valid, (unsigned)(m->a & 255U),
                 (unsigned long)me->dropped);
        send_text(me, me->line);
        me->health = 0;
        next_line(me);
        measure_work(6, start);
        return Q_HANDLED();
    }
    case RX: {
        uint32_t start = measure_us();
        char c = (char)((Notice const *)e)->a;
        unsigned lag = now_ms() - ((Notice const *)e)->b;
        if (lag > me->command_max)
            me->command_max = lag;
        ++me->commands;
        if (c >= 'A' && c <= 'Z') {
            if (me->keyword_len < sizeof(me->keyword) - 1)
                me->keyword[me->keyword_len++] = c;
            me->keyword[me->keyword_len] = 0;
            if (!strcmp(me->keyword, "QSTAT"))
                c = 'q';
            else if (!strcmp(me->keyword, "TASKS") || !strcmp(me->keyword, "STACK"))
                c = 't';
        }
        if (c < 'A' || c > 'Z')
            me->keyword_len = 0;
        switch (c) {
        case 'p':
        case 'n':
            if (!me->probe_busy) {
                me->probe_busy = true;
                notice(Sensor, PROBE, c == 'p' ? 0x68 : 0x69, measure_us());
            } else {
                snprintf(me->line, sizeof(me->line), "DIAG addr=0x%02x status=%u id=0x00\r\n",
                         c == 'p' ? 0x68 : 0x69, BUS_BUSY);
                send_text(me, me->line);
            }
            break;
        case 's':
            me->stats = 0;
            next_line(me);
            break;
        case 't':
            me->os = 0;
            next_line(me);
            break;
        case 'q':
            snprintf(me->line, sizeof(me->line), "ARCHIVE_STAT committed=%lu durable_max_ms=%lu\r\n",
                     (unsigned long)me->stored, (unsigned long)me->durable_max);
            send_text(me, me->line);
            qstat_format(me->line, sizeof(me->line));
            send_text(me, me->line);
            break;
        case 'h':
            send_text(me, "HELP p=id n=NACK d=dump s=stats h=help\r\n");
            break;
        case 'd':
            if (me->mounted && !me->dump_begin && !me->dump_wait && !me->dump_next) {
                me->dump_begin = true;
                next_line(me);
                measure_work(5, start);
                return Q_TRAN(&dumping);
            }
        }
        measure_work(5, start);
        return Q_HANDLED();
    }
    }
    return Q_SUPER(&QHsm_top);
}
static QState idle(Terminal *me, QEvt const *e) {
    (void)e;
    return Q_SUPER(&service);
}
static QState dumping(Terminal *me, QEvt const *e) {
    switch (e->sig) {
    case DUMP_ROW:
        me->dump_wait = false;
        record(me, "JOURNAL", &((Payload const *)e)->row);
        me->dump_next = true;
        next_line(me);
        return Q_HANDLED();
    case DUMP_END:
        me->dump_wait = false;
        if (((Notice const *)e)->a) {
            snprintf(me->line, sizeof(me->line), "JOURNAL overrun seq=%lu\r\n",
                     (unsigned long)((Notice const *)e)->b);
            send_text(me, me->line);
        }
        send_text(me, "JOURNAL end\r\n");
        return Q_TRAN(&idle);
    }
    return Q_SUPER(&service);
}
