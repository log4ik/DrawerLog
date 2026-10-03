#include "board.h"
#include "drawer.h"
#include <stdio.h>
#include <string.h>

static mpu6050_t imu;
static drawer_t drawer;
static volatile bus_status_t bus_state = BUS_OK;
static uint8_t tx_ring[1024], tx_byte, rx_byte;
static volatile unsigned tx_head, tx_tail, rx_head, rx_tail;
static uint8_t rx_ring[16];
static volatile bool tx_active;
static uint32_t dropped;
static uint32_t adc_started, adc_next, state_at;
static bool adc_pending, selftest;
static unsigned dump_index, dump_count;
static drawer_record_t dump_records[32];
static char command;

static bus_status_t hal_status(HAL_StatusTypeDef status)
{
    if (status == HAL_OK) return BUS_OK;
    if (status == HAL_BUSY) return BUS_BUSY;
    if (status == HAL_TIMEOUT) return BUS_TIMEOUT;
    return (HAL_I2C_GetError(&hi2c1) & HAL_I2C_ERROR_AF) ? BUS_NACK : BUS_ERROR;
}

static bus_status_t start_bus(void *ctx, uint8_t address, uint8_t reg, uint8_t *data, size_t len, bool write)
{
    (void)ctx;
    bus_state = BUS_BUSY;
    HAL_StatusTypeDef status = write ?
        HAL_I2C_Mem_Write_IT(&hi2c1, (uint16_t)address << 1, reg, I2C_MEMADD_SIZE_8BIT, data, (uint16_t)len) :
        HAL_I2C_Mem_Read_IT(&hi2c1, (uint16_t)address << 1, reg, I2C_MEMADD_SIZE_8BIT, data, (uint16_t)len);
    if (status != HAL_OK) bus_state = hal_status(status);
    return hal_status(status);
}

static bus_status_t poll_bus(void *ctx) { (void)ctx; return bus_state; }
static void cancel_bus(void *ctx)
{
    (void)ctx;
    HAL_NVIC_DisableIRQ(I2C1_IRQn);
    HAL_I2C_DeInit(&hi2c1);
    HAL_I2C_Init(&hi2c1);
    bus_state = BUS_TIMEOUT;
    HAL_NVIC_EnableIRQ(I2C1_IRQn);
}

void HAL_I2C_MemRxCpltCallback(I2C_HandleTypeDef *h) { if (h == &hi2c1) bus_state = BUS_OK; }
void HAL_I2C_MemTxCpltCallback(I2C_HandleTypeDef *h) { if (h == &hi2c1) bus_state = BUS_OK; }
void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *h) { if (h == &hi2c1) bus_state = hal_status(HAL_ERROR); }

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
    if (next != rx_tail) { rx_ring[rx_head] = rx_byte; rx_head = next; }
    HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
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
    snprintf(line, sizeof(line), "%s seq=%lu ms=%lu flags=0x%03lx events=%s open=%u light=%u adc=%u imu_ok=%u adc_ok=%u ax=%ld ay=%ld az=%ld err=%u\r\n",
        kind, (unsigned long)r->seq, (unsigned long)r->ms, (unsigned long)r->flags, names(r->flags),
        r->open, r->light, r->input.adc, r->input.imu_valid, r->input.adc_valid,
        (long)r->input.imu.ax, (long)r->input.imu.ay, (long)r->input.imu.az, r->input.error);
    log_text(line);
}

void board_start(void)
{
    GPIO_InitTypeDef p = {0};
    p.Pin = ADC_MARKER_PIN; p.Mode = GPIO_MODE_OUTPUT_PP; p.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(ADC_MARKER_PORT, &p);
    HAL_NVIC_SetPriority(I2C1_IRQn, 1, 0); HAL_NVIC_EnableIRQ(I2C1_IRQn);
    HAL_NVIC_SetPriority(USART2_IRQn, 2, 0); HAL_NVIC_EnableIRQ(USART2_IRQn);
    HAL_UART_Receive_IT(&huart2, &rx_byte, 1);
    uint32_t now = HAL_GetTick();
    mpu_init(&imu, (sensor_bus_t){0, start_bus, poll_bus, cancel_bus}, now);
    drawer_init(&drawer, now);
    log_text("DrawerLog lab2 boot mcu=STM32C031C6 uart=115200 clock=48000000\r\n");
    log_text("HELP p=WHO_AM_I n=probe_0x69 d=journal h=help\r\n");
}

void board_step(void)
{
    uint32_t now = HAL_GetTick();
    drawer_input_t input = {0};
    if (mpu_step(&imu, now)) {
        input.imu_fresh = true; input.imu_valid = imu.online;
        input.imu = imu.sample; input.error = imu.status;
    }
    if (!adc_pending && (int32_t)(now - adc_next) >= 0) {
        adc_next = now + 100U; adc_started = now;
        HAL_GPIO_WritePin(ADC_MARKER_PORT, ADC_MARKER_PIN, GPIO_PIN_SET);
        if (HAL_ADC_Start(&hadc1) == HAL_OK) adc_pending = true;
        else { input.adc_fresh = true; input.adc_valid = false; HAL_GPIO_WritePin(ADC_MARKER_PORT, ADC_MARKER_PIN, GPIO_PIN_RESET); }
    }
    if (adc_pending && (__HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_EOC) || (uint32_t)(now - adc_started) >= 5U)) {
        input.adc_fresh = true; input.adc_valid = __HAL_ADC_GET_FLAG(&hadc1, ADC_FLAG_EOC) != 0;
        input.adc = (uint16_t)HAL_ADC_GetValue(&hadc1);
        HAL_ADC_Stop(&hadc1); adc_pending = false;
        HAL_GPIO_WritePin(ADC_MARKER_PORT, ADC_MARKER_PIN, GPIO_PIN_RESET);
    }
    uint32_t events = drawer_step(&drawer, now, HAL_GPIO_ReadPin(CONTACT_PORT, CONTACT_PIN) == GPIO_PIN_RESET, &input);
    if (events) log_record("EVENT", drawer_record(&drawer, drawer.count - 1U));
    HAL_GPIO_WritePin(Led_GPIO_Port, Led_Pin, (drawer.open || drawer.imu_failed || drawer.adc_failed) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    if (!selftest && now >= 250U) {
        char line[192];
        snprintf(line, sizeof(line), "SELFTEST contact=OK adc=%s mpu=%s id=0x%02x error=%u hal_error=%lu\r\n",
            drawer.latest.adc_valid ? "OK" : "FAIL", imu.online ? "OK" : "FAIL", imu.id, imu.status, (unsigned long)HAL_I2C_GetError(&hi2c1));
        log_text(line); selftest = true;
    }
    if ((uint32_t)(now - state_at) >= 1000U) {
        state_at = now; char line[256];
        snprintf(line, sizeof(line), "STATE ms=%lu open=%u light=%u adc=%u mv=%lu ax=%ld ay=%ld az=%ld gx=%ld gy=%ld gz=%ld temp_centi=%ld imu_ok=%u adc_ok=%u count=%u dropped=%lu\r\n",
            (unsigned long)now, drawer.open, drawer.light, drawer.latest.adc, (unsigned long)drawer_millivolts(drawer.latest.adc),
            (long)drawer.latest.imu.ax, (long)drawer.latest.imu.ay, (long)drawer.latest.imu.az,
            (long)drawer.latest.imu.gx, (long)drawer.latest.imu.gy, (long)drawer.latest.imu.gz, (long)drawer.latest.imu.temperature,
            drawer.latest.imu_valid, drawer.latest.adc_valid, drawer.count, (unsigned long)dropped);
        log_text(line);
    }
    if (!command && rx_tail != rx_head) { command = (char)rx_ring[rx_tail]; rx_tail = (rx_tail + 1U) % sizeof(rx_ring); }
    if (command == 'p' || command == 'n') { if (mpu_diagnostic(&imu, command == 'p' ? 0x68 : 0x69)) command = 0; }
    else if (command) {
        if (command == 'd') {
            dump_count = drawer.count; dump_index = 0;
            for (unsigned i = 0; i < dump_count; ++i) dump_records[i] = *drawer_record(&drawer, i);
            log_text("JOURNAL begin\r\n");
        } else if (command == 'h') log_text("HELP p=WHO_AM_I n=probe_0x69 d=journal h=help\r\n");
        command = 0;
    }
    if (imu.diagnostic_ready) {
        char line[96];
        snprintf(line, sizeof(line), "DIAG addr=0x%02x status=%u id=0x%02x\r\n", imu.diagnostic_addr, imu.diagnostic_status, imu.data[0]);
        log_text(line); imu.diagnostic_ready = false;
    }
    if (dump_index < dump_count && tx_used() < 400U) {
        log_record("JOURNAL", &dump_records[dump_index++]);
        if (dump_index == dump_count) log_text("JOURNAL end\r\n");
    }
}
