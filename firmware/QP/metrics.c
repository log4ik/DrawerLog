#include "product.h"
#include <stdio.h>
static measurement_t stats[9];
static const char *const names[] = {"loop",    "imu_service", "contact_logic",   "adc",       "archive",
                                    "command", "telemetry",   "contact_latency", "imu_sample"};
static unsigned peak[4];
static QActive *role(unsigned n) {
    QActive *const actors[] = {Contact, Sensor, Console, Storage};
    return actors[n];
}
void drawerlog_queue_peak(void *queue, unsigned count) {
    for (unsigned i = 0; i < 4; ++i) {
        if (role(i)->eQueue == queue && count > peak[i])
            peak[i] = count;
    }
}
static uint32_t useful, load_at;
void measure_useful(uint32_t start) {
    uint32_t elapsed = measure_us() - start;
    taskENTER_CRITICAL();
    useful += elapsed;
    taskEXIT_CRITICAL();
}
void measure_work(unsigned index, uint32_t start) {
    measure_value(index, measure_us() - start);
    measure_useful(start);
}
void load_format(char *line, unsigned len) {
    uint32_t end = measure_us();
    taskENTER_CRITICAL();
    uint32_t elapsed = useful;
    useful = 0;
    taskEXIT_CRITICAL();
    snprintf(line, len,
             "LOAD useful_fg_us=%lu window_us=%lu spin_cpu_pct=na irq_included=partial "
             "preemption_included=1\r\n",
             (unsigned long)elapsed, (unsigned long)(end - load_at));
    load_at = end;
}
void measure_value(unsigned index, unsigned value) {
    taskENTER_CRITICAL();
    measure_add(&stats[index], value);
    taskEXIT_CRITICAL();
}
void measure_period(unsigned index, uint32_t now, uint32_t due, unsigned period, unsigned deadline) {
    if ((int32_t)(now - due) < 0)
        due = now;
    taskENTER_CRITICAL();
    measure_release(&stats[index], now, due, period, deadline);
    taskEXIT_CRITICAL();
}
void stat_format(char *line, unsigned len, unsigned i) {
    taskENTER_CRITICAL();
    measurement_t s = stats[i];
    taskEXIT_CRITICAL();
    snprintf(line, len,
             "STAT name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu late_ms=%lu jitter_min_ms=%ld "
             "jitter_max_ms=%ld skipped=%lu late_miss=%lu\r\n",
             names[i], (unsigned long)s.count, (unsigned long)s.min,
             (unsigned long)(s.count ? s.sum / s.count : 0), (unsigned long)s.max,
             (unsigned long)s.late_max, (long)s.jitter_min, (long)s.jitter_max, (unsigned long)s.skipped,
             (unsigned long)s.deadline_miss);
}
void os_format(char *line, unsigned len, unsigned i) {
    if (i == 5) {
        snprintf(line, len, "HEAP free=0 min_ever_free=0 total=0 static_objects=1 msp_used=%lu\r\n",
                 (unsigned long)measure_stack());
        return;
    }
    TaskStatus_t s;
    vTaskGetInfo(i == 4 ? xTaskGetIdleTaskHandle() : role(i)->thread, &s, pdTRUE, eInvalid);
    snprintf(line, len,
             "TASK name=%s runtime_us=%lu total_us=%lu free_min_words=%u priority=%u state=%u\r\n",
             s.pcTaskName, (unsigned long)s.ulRunTimeCounter, (unsigned long)measure_us(),
             (unsigned)s.usStackHighWaterMark, (unsigned)s.uxCurrentPriority, (unsigned)s.eCurrentState);
}
extern uint32_t sample_drops, snapshot_drops;
void qstat_format(char *line, unsigned len) {
    snprintf(line, len,
             "QSTAT contact_peak=%u imu_peak=%u uart_peak=%u archive_peak=%u notice_min=%u "
             "payload_min=%u sample_drop=%lu snapshot_drop=%lu\r\n",
             peak[0], peak[1], peak[2], peak[3], (unsigned)QF_getPoolMin(1), (unsigned)QF_getPoolMin(2),
             (unsigned long)sample_drops, (unsigned long)snapshot_drops);
}
