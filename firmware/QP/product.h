#ifndef DRAWERLOG_PRODUCT_H
#define DRAWERLOG_PRODUCT_H
#include "qpc.h"
#include "drawer.h"
#include "measure.h"
enum {
    PULSE = Q_USER_SIG,
    SLICE,
    SAMPLE,
    STORE,
    RESTORE,
    ARCHIVE_READY,
    STORE_OK,
    STORE_FAIL,
    LOG_RECORD,
    SNAPSHOT,
    DUMP,
    DUMP_NEXT,
    DUMP_ROW,
    DUMP_END,
    RX,
    TX_DONE,
    PROBE,
    PROBE_RESULT,
    PROBE_LATENCY
};
typedef struct {
    QEvt super;
    uint32_t a, b;
} Notice;
typedef struct {
    QEvt super;
    drawer_record_t row;
    uint32_t a, b;
} Payload;
extern QActive *const Contact;
extern QActive *const Sensor;
extern QActive *const Storage;
extern QActive *const Console;
void contact_ctor(void);
void sensor_ctor(void);
void storage_ctor(void);
void console_ctor(void);
void notice(QActive *ao, unsigned sig, uint32_t a, uint32_t b);
void payload(QActive *ao, unsigned sig, const drawer_record_t *row, uint32_t a, uint32_t b);
void more(QActive *ao);
uint32_t now_ms(void);
void tx_start(const char *data, unsigned length);
void board_enable_uart(void);
bool board_contact(void);
void archive_marker(bool active);
void board_indicator(bool open, bool alarm);
void board_adc_start(void);
bool board_adc_read(uint16_t *value);
void board_adc_end(void);
sensor_bus_t drawer_bus(void);
bool drawer_bus_edge_ready(void);
void measure_work(unsigned index, uint32_t start);
void measure_period(unsigned index, uint32_t now, uint32_t due, unsigned period, unsigned deadline);
void measure_value(unsigned index, unsigned value);
void measure_useful(uint32_t start);
void load_format(char *line, unsigned len);
void stat_format(char *line, unsigned len, unsigned index);
void os_format(char *line, unsigned len, unsigned index);
void qstat_format(char *line, unsigned len);
extern uint32_t rx_lost, uart_errors, uart_ore;
#endif
