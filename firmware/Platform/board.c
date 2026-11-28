#include "board.h"

#include "drawer.h"
#include "flash_archive.h"
#include "measure.h"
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
static uint32_t rx_lost, uart_errors, command_count, command_max_ms, command_received;
static uint32_t adc_first, imu_first;
static bool contact_previous;
static uint32_t rx_time[16];
static volatile bus_status_t bus_state = BUS_OK;
static uint8_t tx_ring[1024], tx_byte, rx_byte;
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
    GPIO_InitTypeDef p = {0};
    p.Pin = pin; p.Pull = GPIO_PULLUP; p.Speed = GPIO_SPEED_FREQ_LOW;
    p.Mode = release ? GPIO_MODE_INPUT : GPIO_MODE_OUTPUT_OD;
    if (!release) HAL_GPIO_WritePin(GPIOB, pin, GPIO_PIN_RESET);
    HAL_GPIO_Init(GPIOB, &p);
}
#define SCL(v) wire_pin(GPIO_PIN_8, (v) != 0)
#define SDA(v) wire_pin(GPIO_PIN_9, (v) != 0)
#define READ_SCL() (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_8) == GPIO_PIN_SET)
#define READ_SDA() (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_9) == GPIO_PIN_SET)
static uint32_t micros(void) { return (uint16_t)TIM14->CNT; }
static void begin_byte(uint8_t value, bool receive)
{
    bus_byte = value; bus_bit = 0; bus_receiving = receive; bus_phase = 3;
}
static bus_status_t start_bus(void *ctx, uint8_t address, uint8_t reg, uint8_t *data, size_t len, bool write)
{
    (void)ctx;
    if (!READ_SCL() || !READ_SDA()) return BUS_BUSY;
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
    SDA(1); SCL(1); bus_state = BUS_TIMEOUT;
}

static void tx_next(void)
{
    if (tx_tail == tx_head) { tx_active = false; return; }
    tx_byte = tx_ring[tx_tail];
    tx_tail = (tx_tail + 1U) % sizeof(tx_ring);
    tx_active = HAL_UART_Transmit_IT(&huart2, &tx_byte, 1) == HAL_OK;
}
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *h) { if (h == &huart2) tx_next(); }
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *h)
{
    if (h != &huart2) return;
    unsigned next = (rx_head + 1U) % sizeof(rx_ring);
    if (next != rx_tail) { rx_ring[rx_head] = rx_byte; rx_time[rx_head] = HAL_GetTick(); rx_head = next; }
    else ++rx_lost;
    HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
}
void HAL_UART_ErrorCallback(UART_HandleTypeDef *h)
{
    if (h != &huart2) return;
    ++uart_errors; HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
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

static void log_record(const char *kind, const drawer_record_t *r)
{
    char line[256];
    snprintf(line, sizeof(line), "%s seq=%lu boot=%lu ms=%lu flags=0x%03lx events=%s open=%u light=%u adc=%u imu_ok=%u adc_ok=%u ax=%ld ay=%ld az=%ld err=%u\r\n",
        kind, (unsigned long)r->seq, (unsigned long)r->boot, (unsigned long)r->ms, (unsigned long)r->flags, names(r->flags),
        r->open, r->light, r->input.adc, r->input.imu_valid, r->input.adc_valid,
        (long)r->input.imu.ax, (long)r->input.imu.ay, (long)r->input.imu.az, r->input.error);
    log_text(line);
}

void board_start(void)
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
    HAL_NVIC_SetPriority(USART2_IRQn, 2, 0); HAL_NVIC_EnableIRQ(USART2_IRQn);
    HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
    __HAL_RCC_TIM14_CLK_ENABLE();
    TIM14->PSC = 47U; TIM14->ARR = 65535U;
    TIM14->EGR = TIM_EGR_UG; TIM14->CR1 = TIM_CR1_CEN;
    p.Pin = GPIO_PIN_1 | GPIO_PIN_2; p.Mode = GPIO_MODE_OUTPUT_PP;
    HAL_GPIO_Init(GPIOB, &p);
    drawer_init(&drawer, 0);
    archive_open(&archive, flash_archive_io(), &drawer);
    measure_init();
    uint32_t now = HAL_GetTick();
    application_started = now;
    mpu_init(&imu, (sensor_bus_t){0, start_bus, poll_bus, cancel_bus}, now);
    adc_next = now;
    contact_due = now;
    log_text("DrawerLog lab3 build=" BUILD_ID " mcu=STM32C031C6 storage=SD_SPI uart=115200 clock=48000000 timer=TIM14_1MHz\r\n");
    char line[128];
    snprintf(line, sizeof(line), "ARCHIVE boot=%lu recovered=%u rejected=%lu next=%u\r\n",
        (unsigned long)archive.boot, drawer.count, (unsigned long)archive.rejected, archive.slot);
    log_text(line);
    log_text("HELP p=id n=NACK d=dump s=stats h=help\r\n");
}

void board_step(void)
{
    uint32_t now = HAL_GetTick();
    uint32_t entry = measure_us();
    if (previous_loop) measure_add(&stats[0], entry - previous_loop);
    previous_loop = entry;
    uint32_t task_at = entry;
    unsigned phase_before = bus_phase, stage_before = imu.stage;
    bool imu_update = mpu_step(&imu, now);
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
        measure_add(&stats[1], elapsed); useful_us += elapsed;
    }
    static uint32_t serviced_ms = UINT32_MAX;
    if (now == serviced_ms && !imu_update) return;
    serviced_ms = now;
    task_at = measure_us();
    bool low = HAL_GPIO_ReadPin(CONTACT_PORT, CONTACT_PIN) == GPIO_PIN_RESET;
    if (low != contact_previous) {
        contact_previous = low; contact_seen = task_at;
    }
    if ((int32_t)(now - contact_due) >= 0) {
        measure_release(&stats[2], now, contact_due, 1U, 2U);
        contact_due += (now - contact_due + 1U);
    }
    drawer_input_t input = {0};
    if (imu_update) {
        input.imu_fresh = true; input.imu_valid = imu.online;
        input.imu = imu.sample; input.error = imu.status;
    }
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
    if (imu_update && input.imu_valid && !imu_first) imu_first = now;
    uint32_t adc_end = measure_us();
    if (input.adc_fresh || adc_started == now) {
        measure_add(&stats[3], adc_end - task_at); useful_us += adc_end - task_at;
    }
    task_at = adc_end;
    uint32_t events = drawer_step(&drawer, now, low, &input);
    if (events) {
        drawer.journal[(drawer.head + 31U) % 32U].boot = archive.boot;
        const drawer_record_t *record = drawer_record(&drawer, drawer.count - 1U);
        (void)archive_enqueue(&archive, record);
        if (events & (EV_OPEN | EV_CLOSE)) {
            HAL_GPIO_WritePin(GPIOB, GPIO_PIN_1, drawer.open ? GPIO_PIN_SET : GPIO_PIN_RESET);
            uint32_t latency = measure_us() - contact_seen;
            measure_add(&stats[7], latency);
            char line[96];
            snprintf(line, sizeof(line), "REACT seq=%lu edge_us=%lu latency_us=%lu\r\n",
                (unsigned long)record->seq, (unsigned long)contact_seen, (unsigned long)latency);
            log_text(line);
        }
        log_record("EVENT", record);
    }
    uint32_t used = measure_us() - task_at;
    measure_add(&stats[2], used); useful_us += used;
    HAL_GPIO_WritePin(Led_GPIO_Port, Led_Pin, (drawer.open || drawer.imu_failed || drawer.adc_failed) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    if (!selftest && (uint32_t)(now - application_started) >= 250U) {
        char line[192];
        snprintf(line, sizeof(line), "SELFTEST contact=OK adc=%s mpu=%s id=0x%02x error=%u hal_error=%lu\r\n",
            drawer.latest.adc_valid ? "OK" : "FAIL", imu.online ? "OK" : "FAIL", imu.id, imu.status, (unsigned long)HAL_I2C_GetError(&hi2c1));
        log_text(line);
        snprintf(line, sizeof(line), "BUS gpio_idr=%lx odr=%lx mode=%lx pull=%lx scl=%u sda=%u phase=%u\r\n", (unsigned long)GPIOB->IDR, (unsigned long)GPIOB->ODR, (unsigned long)GPIOB->MODER, (unsigned long)GPIOB->PUPDR, READ_SCL(), READ_SDA(), bus_phase);
        log_text(line); selftest = true;
    }
    if ((uint32_t)(now - state_at) >= 1000U) {
        task_at = measure_us();
        state_at = now; char line[256];
        snprintf(line, sizeof(line), "STATE ms=%lu open=%u light=%u adc=%u mv=%lu ax=%ld ay=%ld az=%ld gx=%ld gy=%ld gz=%ld temp_centi=%ld imu_ok=%u adc_ok=%u count=%u dropped=%lu\r\n",
            (unsigned long)now, drawer.open, drawer.light, drawer.latest.adc, (unsigned long)drawer_millivolts(drawer.latest.adc),
            (long)drawer.latest.imu.ax, (long)drawer.latest.imu.ay, (long)drawer.latest.imu.az,
            (long)drawer.latest.imu.gx, (long)drawer.latest.imu.gy, (long)drawer.latest.imu.gz, (long)drawer.latest.imu.temperature,
            drawer.latest.imu_valid, drawer.latest.adc_valid, drawer.count, (unsigned long)dropped);
        log_text(line);
        snprintf(line, sizeof(line), "HEALTH rx_lost=%lu uart_errors=%lu commands=%lu cmd_max_ms=%lu archive_ok=%lu archive_error=%lu archive_lost=%lu pending=%u stack=%lu adc_first_ms=%lu imu_first_ms=%lu heap=%lu\r\n",
            (unsigned long)rx_lost, (unsigned long)uart_errors, (unsigned long)command_count,
            (unsigned long)command_max_ms, (unsigned long)archive.committed,
            (unsigned long)archive.errors, (unsigned long)archive.lost, archive.count,
            (unsigned long)measure_stack(), (unsigned long)adc_first, (unsigned long)imu_first,
            (unsigned long)drawerlog_heap_bytes());
        log_text(line);
        uint32_t current = measure_us();
        snprintf(line, sizeof(line), "LOAD useful_fg_us=%lu window_us=%lu spin_cpu_pct=100 irq_included=partial\r\n",
            (unsigned long)useful_us, (unsigned long)(current - load_at));
        log_text(line); useful_us = 0; load_at = current;
        used = measure_us() - task_at;
        measure_add(&stats[6], used); useful_us += used;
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
        if (mpu_diagnostic(&imu, command == 'p' ? 0x68 : 0x69)) { command = 0; command_work = true; }
    }
    else if (command) {
        command_work = true;
        if (command == 's') stats_row = 0;
        else if (command == 'd' && dump_index >= dump_count) {
            dump_count = drawer.count; dump_index = 0;
            for (unsigned i = 0; i < dump_count; ++i) dump_records[i] = *drawer_record(&drawer, i);
            log_text("JOURNAL begin\r\n");
        } else if (command == 'h') log_text("HELP p=id n=NACK d=dump s=stats h=help\r\n");
        command = 0;
    }
    if (imu.diagnostic_ready) {
        command_work = true;
        char line[96];
        snprintf(line, sizeof(line), "DIAG addr=0x%02x status=%u id=0x%02x\r\n", imu.diagnostic_addr, imu.diagnostic_status, imu.data[0]);
        log_text(line); imu.diagnostic_ready = false;
    }
    /* Formatting dump rows can delay the bit-banged I2C state machine enough
     * to exhaust its transaction timeout. Emit rows between transactions. */
    if (dump_index < dump_count && tx_used() < 400U && !imu.pending) {
        command_work = true;
        log_record("JOURNAL", &dump_records[dump_index++]);
        if (dump_index == dump_count) log_text("JOURNAL end\r\n");
    }
    if (stats_row < 9 && tx_used() < 300U) {
        command_work = true;
        measurement_t *s = &stats[stats_row];
        char line[256];
        snprintf(line, sizeof(line), "STAT name=%s n=%lu min_us=%lu avg_us=%lu max_us=%lu late_ms=%lu jitter_min_ms=%ld jitter_max_ms=%ld skipped=%lu late_miss=%lu\r\n",
            stat_names[stats_row++], (unsigned long)s->count, (unsigned long)s->min,
            (unsigned long)(s->count ? s->sum / s->count : 0), (unsigned long)s->max,
            (unsigned long)s->late_max, (long)s->jitter_min, (long)s->jitter_max,
            (unsigned long)s->skipped, (unsigned long)s->deadline_miss);
        log_text(line);
    }
    used = measure_us() - task_at;
    if (command_work) { measure_add(&stats[5], used); useful_us += used; }
    /* Flash is deliberately not emulated with a delay. One erase or one
     * doubleword per turn, only between I2C transactions. */
    if (!imu.pending && archive.count && !archive.failed) {
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_2, GPIO_PIN_SET);
        task_at = measure_us();
        (void)archive_step(&archive);
        used = measure_us() - task_at;
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_2, GPIO_PIN_RESET);
        measure_add(&stats[4], used); useful_us += used;
    }
}
