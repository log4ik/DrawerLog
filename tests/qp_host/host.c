#include "product.h"
#include <assert.h>
#include <stdatomic.h>
#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void card_open(const char *path);
static _Atomic uint32_t ms;
uint32_t rx_lost, uart_errors, uart_ore;
uint32_t now_ms(void) { return atomic_load(&ms); }
uint32_t measure_us(void) { return now_ms() * 1000U; }
uint32_t measure_stack(void) { return 0; }
uint32_t drawerlog_heap_bytes(void) { return 0; }
void measure_clock_status(uint32_t s[6]) { memset(s, 0, 6 * sizeof(*s)); }
void load_format(char *s, unsigned n) { snprintf(s, n, "HOST_LOAD unavailable\r\n"); }
void measure_useful(uint32_t t) { (void)t; }
void measure_work(unsigned i, uint32_t us) {
    (void)i;
    (void)us;
}
void measure_value(unsigned i, unsigned v) {
    (void)i;
    (void)v;
}
void measure_period(unsigned i, uint32_t n, uint32_t d, unsigned p, unsigned deadline) {
    (void)i;
    (void)n;
    (void)d;
    (void)p;
    (void)deadline;
}
void stat_format(char *s, unsigned n, unsigned i) { snprintf(s, n, "HOST_STAT %u\r\n", i); }
void os_format(char *s, unsigned n, unsigned i) { snprintf(s, n, "HOST_TASK %u\r\n", i); }
void qstat_format(char *s, unsigned n) {
    snprintf(s, n, "HOST_POOL notice=%u record=%u\r\n", QF_getPoolMin(1), QF_getPoolMin(2));
}
void board_enable_uart(void) {}
void archive_marker(bool a) { (void)a; }
void board_indicator(bool o, bool a) {
    (void)o;
    (void)a;
}
bool board_contact(void) {
    unsigned t = now_ms();
    return (t >= 200 && t < 350) || (t >= 1800 && t < 1820);
}
void board_adc_start(void) {}
bool board_adc_read(uint16_t *v) {
    unsigned t = now_ms();
    *v = t >= 450 && t < 1550 ? 1000 : 2200;
    return true;
}
void board_adc_end(void) {}
static bus_status_t result;
static bool stuck_case, slow_uart;
static _Atomic unsigned tx_until;
static bus_status_t start(void *ctx, uint8_t addr, uint8_t reg, uint8_t *out, size_t len, bool wr) {
    (void)ctx;
    unsigned t = now_ms();
    result = addr != 0x68 || (t >= 700 && t < 1150) ? BUS_NACK : BUS_OK;
    if (stuck_case && addr == 0x68 && t >= 700 && t < 1150)
        result = BUS_BUSY;
    if (!wr && result == BUS_OK) {
        memset(out, 0, len);
        if (reg == 0x75)
            out[0] = 0x68;
        if (reg == 0x3b) {
            out[4] = 0x40;
            if (t >= 460 && t < 600)
                out[0] = 0x70;
        }
    }
    return BUS_OK;
}
static bus_status_t poll(void *ctx) {
    (void)ctx;
    return result;
}
static void cancel(void *ctx) {
    (void)ctx;
    if (stuck_case)
        printf("HOST_BUS cancel ms=%u\n", now_ms());
}
bool drawer_bus_edge_ready(void) { return false; }
sensor_bus_t drawer_bus(void) { return (sensor_bus_t){0, start, poll, cancel}; }
void tx_start(const char *buf, unsigned n) {
    static QEvt const done = QEVT_INITIALIZER(TX_DONE);
    assert(fwrite(buf, 1, n, stdout) == n);
    if (slow_uart)
        atomic_store(&tx_until, now_ms() + 1 + n / 4);
    else
        QACTIVE_POST(Console, &done, 0);
}
void notice(QActive *ao, unsigned sig, uint32_t a, uint32_t b) {
    Notice *n = Q_NEW(Notice, sig);
    n->a = a;
    n->b = b;
    QACTIVE_POST(ao, &n->super, 0);
}
void payload(QActive *ao, unsigned sig, const drawer_record_t *r, uint32_t a, uint32_t b) {
    Payload *e = Q_NEW(Payload, sig);
    e->row = *r;
    e->a = a;
    e->b = b;
    QACTIVE_POST(ao, &e->super, 0);
}
void more(QActive *ao) {
    static QEvt const slice = QEVT_INITIALIZER(SLICE);
    QACTIVE_POST(ao, &slice, 0);
}
void QF_onClockTick(void) {
    unsigned t = atomic_fetch_add(&ms, 1) + 1;
    unsigned due = atomic_load(&tx_until);
    if (slow_uart && due && due <= t && atomic_exchange(&tx_until, 0)) {
        static QEvt const done = QEVT_INITIALIZER(TX_DONE);
        QACTIVE_POST(Console, &done, 0);
    }
    QTIMEEVT_TICK_X(0, 0);
    switch (t) {
    case 120:
    case 2200:
        notice(Console, RX, 'd', t);
        break;
    case 360:
        notice(Console, RX, 'p', t);
        break;
    case 390:
        notice(Console, RX, 'n', t);
        break;
    case 1900:
        notice(Console, RX, 'q', t);
        break;
    case 2600:
        QF_enterCriticalSection_();
        QF_stop();
        QF_leaveCriticalSection_();
        break;
    }
}
static pthread_t clock_thread;
static void *drive_clock(void *arg) {
    (void)arg;
    struct timespec interval = {.tv_nsec = 1000000};
    for (unsigned i = 0; i < 2600; ++i) {
        nanosleep(&interval, NULL);
        QF_onClockTick();
    }
    return NULL;
}
void QF_onStartup(void) {
    /* The harness starts its stimulus clock after the framework is running. */
    assert(pthread_create(&clock_thread, NULL, drive_clock, NULL) == 0);
}
void QF_onCleanup(void) {}
Q_NORETURN Q_onError(char const *const module, int_t const id) {
    fprintf(stderr, "QP_ERROR %s %d\n", module, id);
    abort();
}
int main(int argc, char **argv) {
    assert(argc == 2);
    stuck_case = getenv("STUCK_BUS") != NULL;
    slow_uart = getenv("SLOW_UART") != NULL;
    card_open(argv[1]);
    QF_init();
    static QF_MPOOL_EL(Notice) small[20];
    static QF_MPOOL_EL(Payload) large[10];
    QF_poolInit(small, sizeof(small), sizeof(small[0]));
    QF_poolInit(large, sizeof(large), sizeof(large[0]));
    contact_ctor();
    console_ctor();
    sensor_ctor();
    storage_ctor();
    static QEvtPtr queues[4][20];
    QActive *actors[] = {Storage, Sensor, Console, Contact};
    for (unsigned i = 0; i < 4; ++i)
        QActive_start(actors[i], i + 1, queues[i], 20, NULL, 0, NULL);
    QF_setTickRate(0, 0);
    int status = QF_run();
    assert(pthread_join(clock_thread, NULL) == 0);
    return status;
}
