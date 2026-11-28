#include "board.h"

#include "drawer.h"
#include "flash_archive.h"
#include "measure.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "rtos.h"
#include "storage_ring.h"
#include <stdio.h>
#include <string.h>

static mpu6050_t imu;
static drawer_t drawer;
static archive_t archive;
static measurement_t stats[9];
static const char *const stat_names[] = {"loop", "imu_service", "contact_logic", "adc", "archive", "command", "telemetry", "contact_latency", "imu_sample"};
static unsigned stats_row = 9;
static uint32_t last_imu_sample;
extern uint32_t drawerlog_heap_bytes(void);
static uint32_t previous_loop, contact_due, contact_seen, useful_us, load_at;
static QueueHandle_t samples, records;
static StaticQueue_t samples_cb, records_cb;
static uint8_t samples_data[sizeof(drawer_input_t)], records_data[2 * (sizeof(drawer_record_t) + 8)];
typedef struct { drawer_record_t record; uint32_t edge, latency; } event_message_t;
static TaskHandle_t io_handle, storage_handle;
static storage_ring_t storage_ring;
static bool storage_publish(const drawer_record_t *record)
{
    if (!storage_ring_publish(&storage_ring, record)) return false;
    if (storage_handle) xTaskNotifyGive(storage_handle);
    return true;
}
static volatile char diag_request;
static uint32_t event_lost, storage_lost;
static void useful_add(uint32_t value)
{
    taskENTER_CRITICAL(); useful_us += value; taskEXIT_CRITICAL();
}
#ifdef DRAWERLOG_BENCH
extern void drawerlog_bench_rx(void);
extern void drawerlog_bench_start(void);
#endif
static uint32_t uart_ore;
static uint32_t rx_lost, uart_errors, command_count, command_max_ms, command_received;
static uint32_t adc_first, imu_first;
static bool contact_previous;
static uint32_t rx_time[16];
static volatile bus_status_t bus_state = BUS_OK;
static uint8_t tx_ring[512];
static volatile unsigned tx_head, tx_tail, rx_head, rx_tail;
static uint8_t rx_ring[16];
static volatile bool tx_active;
static uint32_t dropped;
static uint32_t adc_started, adc_next, state_at;
static uint32_t application_started;
static bool adc_pending, selftest;
static unsigned dump_index, dump_count;
static drawer_record_t dump_records[32];
static char command;
/* Software I2C over HAL open-drain GPIO: one edge per poll, no busy wait.
 * PB8 SCL and PB9 SDA keep the same external wiring as lab1. */
static uint8_t *bus_data, bus_addr, bus_reg, bus_byte;
static unsigned bus_length, bus_index, bus_bit, bus_phase, bus_operation;
static bool bus_read, bus_receiving;
static uint32_t edge_at;
static bus_status_t bus_result;
static void wire_pin(uint16_t pin, bool release)
{
    /* Pull-up, speed and open-drain type are configured once in setup().
     * Only PB8/PB9 mode changes here; the IMU service owns these pins. */
    unsigned shift = pin == GPIO_PIN_8 ? 16U : 18U;
    uint32_t mode = GPIOB->MODER & ~(3U << shift);
    if (!release) {
        GPIOB->BSRR = (uint32_t)pin << 16U;
        mode |= 1U << shift;
    }
    GPIOB->MODER = mode;
}
#define SCL(v) wire_pin(GPIO_PIN_8, (v) != 0)
#define SDA(v) wire_pin(GPIO_PIN_9, (v) != 0)
#define READ_SCL() (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_8) == GPIO_PIN_SET)
#define READ_SDA() (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_9) == GPIO_PIN_SET)
static uint32_t micros(void) { return (uint16_t)TIM14->CNT; }
static void wire_pause(void)
{
    uint16_t start = (uint16_t)micros();
    while ((uint16_t)(micros() - start) < 5U) { __NOP(); }
}
static void clear_bus(void)
{
    /* UM10204 bus clear: release SDA, clock the incomplete byte, then STOP.
     * A clamped SCL is left released for the next bounded retry. */
    SDA(1);
    for (unsigned i = 0; i < 9; ++i) {
        SCL(0); wire_pause(); SCL(1); wire_pause();
        if (!READ_SCL()) break;
    }
    SCL(0); SDA(0); wire_pause();
    SCL(1); wire_pause(); SDA(1); wire_pause();
}
static void begin_byte(uint8_t value, bool receive)
{
    bus_byte = value; bus_bit = 0; bus_receiving = receive; bus_phase = 3;
}
static bus_status_t start_bus(void *ctx, uint8_t address, uint8_t reg, uint8_t *data, size_t len, bool write)
{
    (void)ctx;
    if (!READ_SCL() || !READ_SDA()) {
        clear_bus();
        if (!READ_SCL() || !READ_SDA()) return BUS_BUSY;
    }
    bus_data = data; bus_addr = address; bus_reg = reg; bus_length = (unsigned)len;
    bus_read = !write; bus_index = 0; bus_operation = 0;
    bus_result = BUS_OK; bus_state = BUS_BUSY; bus_phase = 0;
    edge_at = micros();
    return BUS_OK;
}
static bus_status_t poll_bus(void *ctx)
{
    (void)ctx;
    uint32_t us = micros();
    if ((uint16_t)(us - edge_at) < 5U) return BUS_BUSY;
    edge_at = us;
    switch (bus_phase) {
    case 0: SDA(0); bus_phase = 1; break;                 /* START */
    case 1: SCL(0); begin_byte((uint8_t)(bus_addr << 1), false); break;
    case 3: SDA(bus_receiving || (bus_byte & 0x80U)); bus_phase = 4; break;
    case 4: SCL(1); bus_phase = 5; break;
    case 5:
        if (!READ_SCL()) break;                         /* clock stretching */
        if (bus_receiving) bus_byte = (uint8_t)((bus_byte << 1) | READ_SDA());
        else bus_byte <<= 1;
        SCL(0);
        bus_phase = ++bus_bit == 8U ? 6U : 3U;
        break;
    case 6: SDA(!bus_receiving || bus_index + 1U == bus_length); bus_phase = 7; break;
    case 7: SCL(1); bus_phase = 8; break;
    case 8:
        if (!READ_SCL()) break;
        if (!bus_receiving && READ_SDA()) bus_result = BUS_NACK;
        SCL(0); bus_phase = 9; break;
    case 9:
        if (bus_result != BUS_OK) { bus_phase = 20; break; }
        if (bus_receiving) {
            bus_data[bus_index++] = bus_byte;
            if (bus_index == bus_length) bus_phase = 20;
            else begin_byte(0, true);
        } else if (bus_operation == 0) {
            bus_operation = 1; begin_byte(bus_reg, false);
        } else if (bus_operation == 1) {
            if (bus_read) bus_phase = 10;
            else { bus_operation = 3; begin_byte(bus_data[0], false); }
        } else if (bus_operation == 2) begin_byte(0, true);
        else bus_phase = 20;
        break;
    case 10: SDA(1); bus_phase = 11; break;
    case 11: SCL(1); bus_phase = 12; break;
    case 12: if (READ_SCL()) { SDA(0); bus_phase = 13; } break; /* repeated START */
    case 13: SCL(0); bus_operation = 2; begin_byte((uint8_t)((bus_addr << 1) | 1U), false); break;
    case 20: SDA(0); bus_phase = 21; break;
    case 21: SCL(1); bus_phase = 22; break;
    case 22:
        if (!READ_SCL()) break;
        SDA(1); bus_state = bus_result; return bus_state; /* STOP */
    default: return BUS_ERROR;
    }
    return BUS_BUSY;
}
static void cancel_bus(void *ctx)
{
    (void)ctx;
    clear_bus(); bus_state = BUS_TIMEOUT;
}

static void tx_next(void)
{
    if (tx_tail == tx_head) {
        USART2->CR1 &= ~USART_CR1_TXEIE_TXFNFIE;
        tx_active = false;
        return;
    }
    tx_active = true;
    if (USART2->ISR & UART_FLAG_TXE) {
        USART2->TDR = tx_ring[tx_tail];
        tx_tail = (tx_tail + 1U) % sizeof(tx_ring);
    }
    USART2->CR1 |= USART_CR1_TXEIE_TXFNFIE;
}
static void receive_byte(uint8_t value)
{
    unsigned next = (rx_head + 1U) % sizeof(rx_ring);
    if (next != rx_tail) { rx_ring[rx_head] = value; rx_time[rx_head] = HAL_GetTick(); rx_head = next; }
    else ++rx_lost;
#ifdef DRAWERLOG_BENCH
    drawerlog_bench_rx();
#endif
    if (io_handle) { BaseType_t woken = pdFALSE; vTaskNotifyGiveFromISR(io_handle, &woken); portYIELD_FROM_ISR(woken); }
}
void drawerlog_uart_irq(void)
{
    /* One IRQ owner: HAL is used for initialization, not a second runtime
     * RX/TX transfer state machine alongside the software rings. */
    uint32_t status = USART2->ISR;
    uint32_t errors = status & (USART_ISR_PE | USART_ISR_FE | USART_ISR_NE | USART_ISR_ORE);
    if (status & USART_ISR_RXNE_RXFNE) receive_byte((uint8_t)USART2->RDR);
    if (errors) {
        if (errors & USART_ISR_ORE) ++uart_ore;
        ++uart_errors;
        USART2->ICR = errors;
    }
    if ((USART2->ISR & UART_FLAG_TXE) && (USART2->CR1 & USART_CR1_TXEIE_TXFNFIE)) tx_next();
}

static unsigned tx_used(void) { return (tx_head + sizeof(tx_ring) - tx_tail) % sizeof(tx_ring); }
static void log_text(const char *text)
{
    size_t n = strlen(text);
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (n >= sizeof(tx_ring) - tx_used()) ++dropped;
    else {
        for (size_t i = 0; i < n; ++i) { tx_ring[tx_head] = (uint8_t)text[i]; tx_head = (tx_head + 1U) % sizeof(tx_ring); }
        if (!tx_active) tx_next();
    }
    __set_PRIMASK(primask);
}

static const char *names(uint32_t events)
{
    static char result[128];
    static const char *const labels[] = {"OPEN", "CLOSE", "LIGHT_ON", "LIGHT_OFF", "SHOCK", "TILT", "LEVEL", "MPU_ERROR", "MPU_RECOVER", "ADC_ERROR", "ADC_RECOVER"};
    result[0] = 0;
    for (unsigned i = 0; i < sizeof(labels)/sizeof(labels[0]); ++i) {
        if (events & (1U << i)) { if (result[0]) strcat(result, "+"); strcat(result, labels[i]); }
    }
    return result;
}

static void log_record(const char *kind, const drawer_record_t *r, char *line, size_t capacity)
{
    snprintf(line, capacity, "%s seq=%lu boot=%lu ms=%lu flags=0x%03lx events=%s open=%u light=%u adc=%u imu_ok=%u adc_ok=%u ax=%ld ay=%ld az=%ld err=%u\r\n",
        kind, (unsigned long)r->seq, (unsigned long)r->boot, (unsigned long)r->ms, (unsigned long)r->flags, names(r->flags),
        r->open, r->light, r->input.adc, r->input.imu_valid, r->input.adc_valid,
        (long)r->input.imu.ax, (long)r->input.imu.ay, (long)r->input.imu.az, r->input.error);
    log_text(line);
    if (kind[0] == 'E' && (r->flags & (EV_MPU_ERROR | EV_MPU_RECOVER))) {
        snprintf(line, capacity, "BUS_RECOVERY ms=%lu phase=%u result=%u scl=%u sda=%u\r\n",
            (unsigned long)HAL_GetTick(), bus_phase, (unsigned)bus_state,
            (unsigned)READ_SCL(), (unsigned)READ_SDA());
        log_text(line);
    }
}

static void setup(void)
{
    GPIO_InitTypeDef p = {0};
    p.Pin = ADC_MARKER_PIN; p.Mode = GPIO_MODE_OUTPUT_PP; p.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(ADC_MARKER_PORT, &p);
    HAL_I2C_DeInit(&hi2c1);
    GPIO_InitTypeDef bus_pin = {0};
    bus_pin.Pin = GPIO_PIN_8 | GPIO_PIN_9;
    bus_pin.Mode = GPIO_MODE_OUTPUT_OD; bus_pin.Pull = GPIO_PULLUP;
    bus_pin.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &bus_pin);
    SCL(1); SDA(1);
    HAL_NVIC_SetPriority(USART2_IRQn, 3, 0); HAL_NVIC_EnableIRQ(USART2_IRQn);
    USART2->ICR = USART_ICR_PECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_ORECF;
    USART2->CR3 |= USART_CR3_EIE;
    USART2->CR1 |= USART_CR1_RXNEIE_RXFNEIE | USART_CR1_PEIE;
    p.Pin = GPIO_PIN_1 | GPIO_PIN_2; p.Mode = GPIO_MODE_OUTPUT_PP;
    HAL_GPIO_Init(GPIOB, &p);
    drawer_init(&drawer, 0);
    archive_open(&archive, flash_archive_io(), &drawer);
    uint32_t now = HAL_GetTick();
    application_started = now;
    mpu_init(&imu, (sensor_bus_t){0, start_bus, poll_bus, cancel_bus}, now);
    adc_next = now;
    contact_due = now;
    log_text("DrawerLog lab4 build=" BUILD_ID " mcu=STM32C031C6 storage=SD_SPI uart=115200 clock=48000000 timer=TIM14_HAL_absolute_VCD\r\n");
    char line[128];
    snprintf(line, sizeof(line), "ARCHIVE boot=%lu recovered=%u rejected=%lu next=%u\r\n",
        (unsigned long)archive.boot, drawer.count, (unsigned long)archive.rejected, archive.slot);
    log_text(line);
    log_text("HELP p=id n=NACK d=dump s=stats h=help\r\n");
}

static void sensor_task(void *arg)
{
    (void)arg;
    for (;;) {
    uint32_t now = HAL_GetTick();
    uint32_t entry = measure_us();
    if (previous_loop) measure_add(&stats[0], entry - previous_loop);
    previous_loop = entry;
    uint32_t task_at = entry;
    if (diag_request && mpu_diagnostic(&imu, diag_request == 'p' ? 0x68 : 0x69)) diag_request = 0;
    unsigned phase_before = bus_phase, stage_before = imu.stage;
    bool imu_update = mpu_step(&imu, now);
    if (imu_update) {
        drawer_input_t value = {0}; value.imu_fresh = true; value.imu_valid = imu.online; value.imu = imu.sample; value.error = imu.status;
        xQueueOverwrite(samples, &value);
        if (imu.online && !imu_first) imu_first = now;
    }
    if (imu_update && imu.online) {
        measure_add(&stats[8], (now - imu.started) * 1000U);
        if (last_imu_sample) {
            int32_t jitter = (int32_t)(now - last_imu_sample) - 100;
            if (jitter < stats[8].jitter_min) stats[8].jitter_min = jitter;
            if (jitter > stats[8].jitter_max) stats[8].jitter_max = jitter;
            if (now - last_imu_sample > 200U) ++stats[8].skipped;
        }
        last_imu_sample = now;
    }
    if (bus_phase != phase_before || imu.stage != stage_before || imu_update) {
        uint32_t elapsed = measure_us() - task_at;
        measure_add(&stats[1], elapsed); useful_add(elapsed);
    }
        if (!imu.pending) vTaskDelay(1);
    }
}
static void application_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
    uint32_t now = HAL_GetTick();
    uint32_t task_at = measure_us();
    bool low = HAL_GPIO_ReadPin(CONTACT_PORT, CONTACT_PIN) == GPIO_PIN_RESET;
    if (low != contact_previous) {
        contact_previous = low; contact_seen = task_at;
    }
    if ((int32_t)(now - contact_due) >= 0) {
        measure_release(&stats[2], now, contact_due, 1U, 2U);
        contact_due += (now - contact_due + 1U);
    }
    drawer_input_t input = {0};
    (void)xQueueReceive(samples, &input, 0);
    if (!adc_pending && (int32_t)(now - adc_next) >= 0) {
        measure_release(&stats[3], now, adc_next, 100U, 5U);
        adc_next += ((now - adc_next) / 100U + 1U) * 100U; adc_started = now;
        HAL_GPIO_WritePin(ADC_MARKER_PORT, ADC_MARKER_PIN, GPIO_PIN_SET);
        if (HAL_ADC_Start(&hadc1) == HAL_OK) adc_pending = true;
        else { input.adc_fresh = true; input.adc_valid = false; HAL_GPIO_WritePin(ADC_MARKER_PORT, ADC_MARKER_PIN, GPIO_PIN_RESET); }
    }
    if (adc_pending && (__HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_EOC) || (uint32_t)(now - adc_started) >= 5U)) {
        input.adc_fresh = true; input.adc_valid = __HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_EOC) != 0;
        input.adc = (uint16_t)HAL_ADC_GetValue(&hadc1);
        HAL_ADC_Stop(&hadc1); adc_pending = false;
        if (input.adc_valid && !adc_first) adc_first = now;
        HAL_GPIO_WritePin(ADC_MARKER_PORT, ADC_MARKER_PIN, GPIO_PIN_RESET);
    }
    uint32_t adc_end = measure_us();
    if (input.adc_fresh || adc_started == now) {
        measure_add(&stats[3], adc_end - task_at); useful_add(adc_end - task_at);
    }
    task_at = adc_end;
    uint32_t events = drawer_step(&drawer, now, low, &input);
    if (events) {
        drawer.journal[(drawer.head + 31U) % 32U].boot = archive.boot;
        const drawer_record_t *record = drawer_record(&drawer, drawer.count - 1U);
        if (!storage_publish(record)) ++storage_lost;
        event_message_t message = {.record = *record};
        if (events & (EV_OPEN | EV_CLOSE)) {
            HAL_GPIO_WritePin(GPIOB, GPIO_PIN_1, drawer.open ? GPIO_PIN_SET : GPIO_PIN_RESET);
            message.edge = contact_seen; message.latency = measure_us() - contact_seen;
            measure_add(&stats[7], message.latency);
        }
        if (xQueueSend(records, &message, 0) != pdPASS) ++event_lost;
        xTaskNotifyGive(io_handle);
    }
    uint32_t used = measure_us() - task_at;
    measure_add(&stats[2], used); useful_add(used);
    HAL_GPIO_WritePin(Led_GPIO_Port, Led_Pin, (drawer.open || drawer.imu_failed || drawer.adc_failed) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    xTaskDelayUntil(&last, 1);
    }
}
static void os_report(char *line, size_t capacity);
extern void measure_clock_status(uint32_t snapshot[6]);
static void io_task(void *arg)
{
    (void)arg;
    char line[256];
    for (;;) {
    (void)ulTaskNotifyTake(pdTRUE, 1);
    uint32_t now = HAL_GetTick(), task_at, used;
    struct { drawer_input_t latest; bool open, light; unsigned count; } view;
    taskENTER_CRITICAL(); view.latest = drawer.latest; view.open = drawer.open; view.light = drawer.light; view.count = drawer.count; taskEXIT_CRITICAL();
    event_message_t message;
    if (xQueueReceive(records, &message, 0) == pdPASS) {
        if (message.record.flags & (EV_OPEN | EV_CLOSE)) {
            snprintf(line, sizeof(line), "REACT seq=%lu edge_us=%lu latency_us=%lu\r\n", (unsigned long)message.record.seq, (unsigned long)message.edge, (unsigned long)message.latency);
            log_text(line);
        }
        log_record("EVENT", &message.record, line, sizeof(line));
    }
    if (!selftest && (uint32_t)(now - application_started) >= 250U) {
        snprintf(line, sizeof(line), "SELFTEST contact=OK adc=%s mpu=%s id=0x%02x error=%u hal_error=%lu\r\n",
            view.latest.adc_valid ? "OK" : "FAIL", imu.online ? "OK" : "FAIL", imu.id, imu.status, (unsigned long)HAL_I2C_GetError(&hi2c1));
        log_text(line);
        snprintf(line, sizeof(line), "BUS gpio_idr=%lx odr=%lx mode=%lx pull=%lx scl=%u sda=%u phase=%u\r\n", (unsigned long)GPIOB->IDR, (unsigned long)GPIOB->ODR, (unsigned long)GPIOB->MODER, (unsigned long)GPIOB->PUPDR, READ_SCL(), READ_SDA(), bus_phase);
        log_text(line); selftest = true;
    }
    if ((uint32_t)(now - state_at) >= 1000U) {
        task_at = measure_us();
        state_at = now;
        snprintf(line, sizeof(line), "STATE ms=%lu open=%u light=%u adc=%u mv=%lu ax=%ld ay=%ld az=%ld gx=%ld gy=%ld gz=%ld temp_centi=%ld imu_ok=%u adc_ok=%u count=%u dropped=%lu\r\n",
            (unsigned long)now, view.open, view.light, view.latest.adc, (unsigned long)drawer_millivolts(view.latest.adc),
            (long)view.latest.imu.ax, (long)view.latest.imu.ay, (long)view.latest.imu.az,
            (long)view.latest.imu.gx, (long)view.latest.imu.gy, (long)view.latest.imu.gz, (long)view.latest.imu.temperature,
            view.latest.imu_valid, view.latest.adc_valid, view.count, (unsigned long)dropped);
        log_text(line);
        snprintf(line, sizeof(line), "HEALTH rx_lost=%lu uart_errors=%lu commands=%lu cmd_max_ms=%lu archive_ok=%lu archive_error=%lu archive_lost=%lu pending=%u stack=%lu adc_first_ms=%lu imu_first_ms=%lu heap=%lu\r\n",
            (unsigned long)rx_lost, (unsigned long)uart_errors, (unsigned long)command_count,
            (unsigned long)command_max_ms, (unsigned long)archive.committed,
            (unsigned long)archive.errors, (unsigned long)(archive.lost + storage_lost), archive.count,
            (unsigned long)measure_stack(), (unsigned long)adc_first, (unsigned long)imu_first,
            (unsigned long)drawerlog_heap_bytes());
        log_text(line);
        snprintf(line, sizeof(line), "UART_ERRORS callbacks=%lu ore=%lu\r\n",
            (unsigned long)uart_errors, (unsigned long)uart_ore);
        log_text(line);
        uint32_t clock[6]; measure_clock_status(clock);
        snprintf(line, sizeof(line), "CLOCK_BACKWARD n=%lu before=%lu after=%lu coarse_us=%lu phase=%lu ipsr=%lu\r\n",
            (unsigned long)clock[0], (unsigned long)clock[1], (unsigned long)clock[2],
            (unsigned long)clock[3], (unsigned long)clock[4], (unsigned long)clock[5]);
        log_text(line);
        snprintf(line, sizeof(line), "RTOS_LOSS event=%lu storage=%lu tick=%u\r\n", (unsigned long)event_lost, (unsigned long)storage_lost, (unsigned)configTICK_RATE_HZ);
        log_text(line);
        uint32_t current = measure_us();
        uint32_t useful_snapshot; taskENTER_CRITICAL(); useful_snapshot = useful_us; useful_us = 0; taskEXIT_CRITICAL();
        snprintf(line, sizeof(line), "LOAD useful_fg_us=%lu window_us=%lu spin_cpu_pct=na irq_included=partial preemption_included=1\r\n",
            (unsigned long)useful_snapshot, (unsigned long)(current - load_at));
        log_text(line); load_at = current;
        used = measure_us() - task_at;
        measure_add(&stats[6], used); useful_add(used);
    }
    task_at = measure_us();
    bool command_work = false;
    if (!command && rx_tail != rx_head) {
        command_work = true;
        command = (char)rx_ring[rx_tail]; command_received = rx_time[rx_tail];
        rx_tail = (rx_tail + 1U) % sizeof(rx_ring);
        ++command_count;
        /* RX IRQ may have arrived after the loop's earlier snapshot of now. */
        uint32_t latency = HAL_GetTick() - command_received;
        if (latency > command_max_ms) command_max_ms = latency;
    }
    if (command == 'p' || command == 'n') {
        if (!diag_request) { diag_request = command; command = 0; command_work = true; }
    }
    else if (command && (command != 't' || !imu.pending)) {
        command_work = true;
        if (command == 't') os_report(line, sizeof(line));
        else if (command == 's') stats_row = 0;
        else if (command == 'd' && dump_index >= dump_count) {
            taskENTER_CRITICAL();
            dump_count = drawer.count; dump_index = 0;
            for (unsigned i = 0; i < dump_count; ++i) dump_records[i] = *drawer_record(&drawer, i);
            taskEXIT_CRITICAL();
            log_text("JOURNAL begin\r\n");
            if (dump_count == 0) log_text("JOURNAL end\r\n");
        } else if (command == 'h') log_text("HELP p=id n=NACK d=dump s=stats h=help\r\n");
        command = 0;
    }
    if (imu.diagnostic_ready) {
        command_work = true;
        snprintf(line, sizeof(line), "DIAG addr=0x%02x status=%u id=0x%02x\r\n", imu.diagnostic_addr, imu.diagnostic_status, imu.data[0]);
        log_text(line); imu.diagnostic_ready = false;
    }
    /* Formatting dump rows can delay the bit-banged I2C state machine enough
     * to exhaust its transaction timeout. Emit rows between transactions. */
    if (dump_index < dump_count && tx_used() < 400U && !imu.pending) {
        command_work = true;
        log_record("JOURNAL", &dump_records[dump_index++], line, sizeof(line));
        if (dump_index == dump_count) log_text("JOURNAL end\r\n");
    }
    if (stats_row < 9 && tx_used() < 300U && !imu.pending) {
        command_work = true;
        measurement_t snapshot;
        taskENTER_CRITICAL(); snapshot = stats[stats_row]; taskEXIT_CRITICAL();
        measurement_t *s = &snapshot;
        snprintf(line, sizeof(line), "STAT name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu late_ms=%lu jitter_min_ms=%ld jitter_max_ms=%ld skipped=%lu late_miss=%lu\r\n",
            stat_names[stats_row++], (unsigned long)s->count, (unsigned long)s->min,
            (unsigned long)(s->count ? s->sum / s->count : 0), (unsigned long)s->max,
            (unsigned long)s->late_max, (long)s->jitter_min, (long)s->jitter_max,
            (unsigned long)s->skipped, (unsigned long)s->deadline_miss);
        log_text(line);
    }
    used = measure_us() - task_at;
    if (command_work) { measure_add(&stats[5], used); useful_add(used); }
    }
}
static void storage_task(void *arg)
{
    (void)arg;
    for (;;) {
        const drawer_record_t *record = storage_ring_peek(&storage_ring);
        if (!record) {
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        (void)archive_enqueue(&archive, record);
        storage_ring_release(&storage_ring);
        while (archive.count && !archive.failed) {
            HAL_GPIO_WritePin(GPIOB, GPIO_PIN_2, GPIO_PIN_SET);
            uint32_t start = measure_us();
            (void)archive_step(&archive);
            uint32_t elapsed = measure_us() - start;
            measure_add(&stats[4], elapsed);
            useful_add(elapsed);
            HAL_GPIO_WritePin(GPIOB, GPIO_PIN_2, GPIO_PIN_RESET);
        }
    }
}

static StaticTask_t task_cb[5];
static StackType_t acquisition_stack[128], sensor_stack[96], io_stack[352], storage_stack[96], idle_stack[64];
static TaskHandle_t acquisition_handle, sensor_handle;
static bool scheduler_running, hal_timer_active;

/* Diagnostic output avoids libc and kernel calls after a Cortex-M0+ fault. */
static void fault_text(const char *text)
{
    while (*text) {
        while (!(USART2->ISR & UART_FLAG_TXE)) { }
        USART2->TDR = (uint8_t)*text++;
    }
}
static void fault_hex(const char *name, uint32_t value)
{
    fault_text(name);
    for (int shift = 28; shift >= 0; shift -= 4) {
        while (!(USART2->ISR & UART_FLAG_TXE)) { }
        USART2->TDR = (uint8_t)"0123456789abcdef"[(value >> shift) & 15U];
    }
}
__attribute__((used, externally_visible, noreturn, noinline))
void drawerlog_fault_dump(const uint32_t *frame, uint32_t exception_return)
{
    __disable_irq();
    GPIOA->BSRR = GPIO_PIN_12;
    USART2->CR1 &= ~(USART_CR1_TXEIE_TXFNFIE | USART_CR1_TCIE);
    fault_text("\r\nFATAL hardfault");
    fault_hex(" exc=", exception_return);
    fault_hex(" psp=", __get_PSP());
    fault_hex(" msp=", __get_MSP());
    uintptr_t address = (uintptr_t)frame;
    if (address >= 0x20000000U && address <= 0x20003000U - 32U) {
        fault_hex(" r0=", frame[0]); fault_hex(" r1=", frame[1]);
        fault_hex(" r2=", frame[2]); fault_hex(" r3=", frame[3]);
        fault_hex(" r12=", frame[4]); fault_hex(" lr=", frame[5]);
        fault_hex(" pc=", frame[6]); fault_hex(" xpsr=", frame[7]);
    } else fault_text(" bad_frame=1");
    fault_text("\r\n");
    for (;;) { }
}
__attribute__((naked)) void HardFault_Handler(void)
{
    __asm volatile(
        "mov r1, lr\n"
        "movs r2, #4\n"
        "tst r1, r2\n"
        "beq 1f\n"
        "mrs r0, psp\n"
        "b 2f\n"
        "1: mrs r0, msp\n"
        "2: b drawerlog_fault_dump\n" ::: "memory");
}

void drawerlog_fatal(const char *kind)
{
    __disable_irq();
    GPIOA->BSRR = GPIO_PIN_12;
    const char *prefix = "\r\nFATAL ";
    for (unsigned part = 0; part < 3; ++part) {
        const char *p = part == 0 ? prefix : part == 1 ? kind : "\r\n";
        while (*p) {
            while (!(USART2->ISR & UART_FLAG_TXE)) { }
            USART2->TDR = (uint8_t)*p++;
        }
    }
    for (;;) { }
}
void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task; __disable_irq();
    GPIOA->BSRR = GPIO_PIN_12;
    for (unsigned part = 0; part < 3; ++part) {
        const char *p = part == 0 ? "\r\nFATAL stack-overflow task=" : part == 1 ? name : "\r\n";
        while (*p) {
            while (!(USART2->ISR & UART_FLAG_TXE)) { }
            USART2->TDR = (uint8_t)*p++;
        }
    }
    for (;;) { }
}
void vApplicationMallocFailedHook(void) { drawerlog_fatal("heap-exhausted"); }
void vApplicationGetIdleTaskMemory(StaticTask_t **cb, StackType_t **stack, configSTACK_DEPTH_TYPE *depth)
{
    *cb = &task_cb[4]; *stack = idle_stack; *depth = 64;
}
void drawerlog_switch(void *task)
{
#ifdef DRAWERLOG_BENCH
    extern unsigned drawerlog_bench_task_id(void *);
    unsigned id = drawerlog_bench_task_id(task);
#else
    unsigned id = task == acquisition_handle ? 1 : task == sensor_handle ? 2 : task == io_handle ? 3 : task == storage_handle ? 4 : 0;
#endif
    GPIOA->BSRR = ((7U ^ id) << (8 + 16)) | (id << 8);
}
void drawerlog_tick_marker(int high) { GPIOA->BSRR = 1U << (11 + (high ? 0 : 16)); }
extern void FreeRTOS_Tick_Handler(void);
void SysTick_Handler(void)
{
    if (!scheduler_running) { if (!hal_timer_active) HAL_IncTick(); return; }
    drawerlog_tick_marker(1);
    FreeRTOS_Tick_Handler();
    drawerlog_tick_marker(0);
}
void drawerlog_hal_timer_start(void)
{
    __HAL_RCC_TIM3_CLK_ENABLE();
    TIM3->PSC = 47; TIM3->ARR = 999; TIM3->EGR = TIM_EGR_UG; TIM3->SR = 0;
    TIM3->DIER = TIM_DIER_UIE;
    HAL_NVIC_SetPriority(TIM3_IRQn, 1, 0); HAL_NVIC_EnableIRQ(TIM3_IRQn);
    hal_timer_active = true; TIM3->CR1 = TIM_CR1_CEN;
}
void TIM3_IRQHandler(void)
{
    if (TIM3->SR & TIM_SR_UIF) { TIM3->SR = 0; HAL_IncTick(); }
}
static void os_report(char *line, size_t capacity)
{
    TaskHandle_t handles[] = {io_handle, acquisition_handle, sensor_handle, storage_handle, xTaskGetIdleTaskHandle()};
    TaskStatus_t state;
    uint32_t total = measure_us();
    for (unsigned i = 0; i < sizeof(handles)/sizeof(handles[0]); ++i) {
        vTaskGetInfo(handles[i], &state, pdTRUE, eInvalid);
        snprintf(line, capacity, "TASK name=%s runtime_us=%lu total_us=%lu free_min_words=%u priority=%u state=%u\r\n", state.pcTaskName, (unsigned long)state.ulRunTimeCounter, (unsigned long)total, (unsigned)state.usStackHighWaterMark, (unsigned)state.uxCurrentPriority, (unsigned)state.eCurrentState);
        while (strlen(line) >= sizeof(tx_ring) - tx_used()) vTaskDelay(1);
        log_text(line);
    }
    snprintf(line, capacity, "HEAP free=0 min_ever_free=0 total=0 static_objects=1 msp_used=%lu\r\n", (unsigned long)measure_stack());
    while (strlen(line) >= sizeof(tx_ring) - tx_used()) vTaskDelay(1);
    log_text(line);
}
static void io_start(void *arg)
{
    (void)arg;
    /* SD scan and formatting run on the existing UART task stack (PSP). */
    setup();
#ifdef DRAWERLOG_BENCH
    drawerlog_bench_start();
    drawerlog_fatal("bench-returned");
#endif
    samples = xQueueCreateStatic(1, sizeof(drawer_input_t), samples_data, &samples_cb);
    records = xQueueCreateStatic(2, sizeof(event_message_t), records_data, &records_cb);
    configASSERT(samples && records);
    acquisition_handle = xTaskCreateStatic(application_task, "contact", 128, NULL, 4, acquisition_stack, &task_cb[1]);
    sensor_handle = xTaskCreateStatic(sensor_task, "imu", 96, NULL, 2, sensor_stack, &task_cb[2]);
    storage_handle = xTaskCreateStatic(storage_task, "archive", 96, NULL, 1, storage_stack, &task_cb[3]);
    configASSERT(io_handle && acquisition_handle && sensor_handle && storage_handle);
    io_task(NULL);
}
void drawerlog_rtos_start(void)
{
    __HAL_RCC_TIM14_CLK_ENABLE();
    TIM14->PSC = 47U; TIM14->ARR = 65535U;
    TIM14->EGR = TIM_EGR_UG; TIM14->CR1 = TIM_CR1_CEN;
    drawerlog_hal_timer_start();
    measure_init();
    GPIO_InitTypeDef pins = {0}; pins.Pin = GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12;
#ifdef DRAWERLOG_BENCH
    pins.Pin |= GPIO_PIN_7;
#endif
    pins.Mode = GPIO_MODE_OUTPUT_PP; pins.Speed = GPIO_SPEED_FREQ_HIGH; HAL_GPIO_Init(GPIOA, &pins);
    io_handle = xTaskCreateStatic(io_start, "uart", 352, NULL, 3, io_stack, &task_cb[0]);
    configASSERT(io_handle);
    scheduler_running = true;
    vTaskStartScheduler();
    drawerlog_fatal("scheduler-returned");
}
void drawerlog_bench_print(const char *text) { log_text(text); }
