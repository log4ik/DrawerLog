/* Isolated kernel experiments. This image does not establish product FR. */
#include "board.h"
#include "measure.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include <stdio.h>
#include <stdbool.h>

extern void drawerlog_bench_print(const char *text);
static StaticTask_t control_cb, high_cb, medium_cb, low_cb;
static StackType_t control_stack[192], high_stack[192], medium_stack[96], low_stack[128];
static TaskHandle_t control, high, medium, low;
unsigned drawerlog_bench_task_id(void *task)
{
    return task == high ? 1 : task == medium ? 2 : task == low ? 3 : task == control ? 4 : 0;
}
static StaticSemaphore_t mutex_cb, binary_cb;
static SemaphoreHandle_t mutex, binary, selected;
static StaticQueue_t queue_cb;
static uint8_t queue_data[4 * sizeof(uint32_t)];
static QueueHandle_t queue;
enum { PING, INVERSION, STARVE, QUEUE };
static volatile unsigned mode, source;
static volatile bool held, low_progress_mode;
static volatile uint32_t sent_at, latency, progress, consumed;
static uint32_t low_before, low_after, idle_before, idle_after;
static TickType_t ticks(unsigned ms) { TickType_t n = pdMS_TO_TICKS(ms); return n ? n : 1; }
static void spin(unsigned ms) { uint32_t start = HAL_GetTick(); while (HAL_GetTick() - start < ms) { __asm volatile ("nop"); } }
static void runtime(uint32_t *low_time, uint32_t *idle_time)
{
    TaskStatus_t states[7]; UBaseType_t n = uxTaskGetSystemState(states, 7, NULL);
    *low_time = *idle_time = 0;
    for (UBaseType_t i = 0; i < n; ++i) {
        if (states[i].xHandle == low) *low_time = states[i].ulRunTimeCounter;
        if (states[i].uxBasePriority == 0) *idle_time = states[i].ulRunTimeCounter;
    }
}
void drawerlog_bench_irq_entry(void)
{
    if (!high || mode != PING || !(USART2->ISR & UART_FLAG_RXNE)) return;
    GPIOA->BSRR = GPIO_PIN_12;
    sent_at = measure_us(); source = 1;
}
void drawerlog_bench_rx(void)
{
    if (!high || mode != PING) return;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(high, &woken); portYIELD_FROM_ISR(woken);
}
static void high_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (mode == PING) {
            latency = measure_us() - sent_at; GPIOA->BSRR = (uint32_t)GPIO_PIN_12 << 16;
            xTaskNotifyGive(control);
        } else if (mode == INVERSION) {
            uint32_t start = measure_us();
            xSemaphoreTake(selected, portMAX_DELAY);
            latency = measure_us() - start;
            xSemaphoreGive(selected); xTaskNotifyGive(control);
        } else if (mode == STARVE) {
            runtime(&low_before, &idle_before); spin(200); runtime(&low_after, &idle_after);
            xTaskNotifyGive(control);
        }
    }
}
static void medium_task(void *arg)
{
    (void)arg;
    for (;;) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); spin(200); }
}
static void low_task(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (mode == INVERSION) {
            xSemaphoreTake(selected, portMAX_DELAY); held = true;
            vTaskDelay(ticks(5)); spin(80); xSemaphoreGive(selected);
        } else if (mode == STARVE) {
            while (low_progress_mode) { ++progress; vTaskDelay(1); }
        } else if (mode == QUEUE) {
            uint32_t value;
            while (xQueueReceive(queue, &value, ticks(50)) == pdPASS) { ++consumed; vTaskDelay(ticks(10)); }
        }
    }
}
static StackType_t overflow_backing[160];
static StaticTask_t overflow_cb;
static volatile bool overflow_progress;
__attribute__((noinline)) static void pressure(void)
{
    volatile uint8_t bytes[224];
    for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = (uint8_t)i;
    __asm volatile ("" : : "r" (bytes) : "memory");
}
static void overflow_task(void *arg)
{
    (void)arg; pressure(); overflow_progress = true;
    for (;;) vTaskDelay(1);
}
static void control_task(void *arg)
{
    (void)arg; char line[192];
#if DRAWERLOG_BENCH == 2 || DRAWERLOG_BENCH == 3 || DRAWERLOG_BENCH == 5
    /* A larger backing allocation contains the deliberate logical-stack spill. */
    for (unsigned i = 0; i < 160; ++i) overflow_backing[i] = 0xa5a5a5a5;
#if DRAWERLOG_BENCH == 5
    TaskHandle_t pressure_handle = xTaskCreateStatic(overflow_task, "pressure", 128, NULL, 4, overflow_backing + 32, &overflow_cb);
    configASSERT(pressure_handle);
    vTaskDelay(ticks(100));
    unsigned free_words = (unsigned)uxTaskGetStackHighWaterMark(pressure_handle);
    snprintf(line, sizeof(line), "BENCH STACK_CONTROL nominal_bytes=512 used_bytes=%u free_min_words=%u guard_corrupt=%u progress=%u\r\n", 512-free_words*4, free_words, overflow_backing[31] != 0xa5a5a5a5, overflow_progress);
    drawerlog_bench_print(line);
#else
    configASSERT(xTaskCreateStatic(overflow_task, "short-stack", 32, NULL, 4, overflow_backing + 128, &overflow_cb));
    vTaskDelay(ticks(100));
    snprintf(line, sizeof(line), "BENCH STACK check=%u nominal_bytes=128 guard_corrupt=%u progress=%u\r\n", (unsigned)configCHECK_FOR_STACK_OVERFLOW, overflow_backing[127] != 0xa5a5a5a5, overflow_progress);
    drawerlog_bench_print(line);
#endif
#elif DRAWERLOG_BENCH == 4
    drawerlog_bench_print("BENCH HEAP create_queue bytes=1024\r\n");
    vTaskDelay(ticks(100));
    (void)xQueueCreate(256, sizeof(uint32_t));
    drawerlog_fatal("heap-allocation-unexpected-success");
#else
    mode = PING;
    for (unsigned i = 0; i < 30; ++i) {
        source = 0; GPIOA->BSRR = GPIO_PIN_12; sent_at = measure_us();
        xTaskNotifyGive(high); ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        snprintf(line, sizeof(line), "BENCH NOTIFY i=%u latency_us=%lu source=%u\r\n", i, (unsigned long)latency, source);
        drawerlog_bench_print(line); vTaskDelay(ticks(50));
    }
    drawerlog_bench_print("BENCH ISR_READY send30bytes\r\n");
    for (unsigned i = 0; i < 30; ++i) {
        if (!ulTaskNotifyTake(pdTRUE, ticks(5000))) { drawerlog_bench_print("BENCH ISR_TIMEOUT\r\n"); break; }
        snprintf(line, sizeof(line), "BENCH ISR i=%u latency_us=%lu source=%u\r\n", i, (unsigned long)latency, source);
        drawerlog_bench_print(line);
    }
    mode = INVERSION;
    for (unsigned variant = 0; variant < 2; ++variant) {
        selected = variant ? binary : mutex;
        for (unsigned i = 0; i < 30; ++i) {
            held = false; xTaskNotifyGive(low);
            while (!held) vTaskDelay(1);
            xTaskNotifyGive(high); xTaskNotifyGive(medium);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            snprintf(line, sizeof(line), "BENCH INVERSION kind=%s i=%u wait_us=%lu\r\n", variant ? "binary" : "mutex", i, (unsigned long)latency);
            drawerlog_bench_print(line); vTaskDelay(ticks(100));
        }
    }
    mode = STARVE; low_progress_mode = true; xTaskNotifyGive(low); vTaskDelay(ticks(20));
    uint32_t before = progress; xTaskNotifyGive(high); ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    uint32_t during = progress; vTaskDelay(ticks(100)); low_progress_mode = false;
    snprintf(line, sizeof(line), "BENCH STARVE progress_before=%lu after_busy=%lu after_recovery=%lu low_runtime_us=%lu idle_runtime_us=%lu\r\n", (unsigned long)before, (unsigned long)during, (unsigned long)progress, (unsigned long)(low_after-low_before), (unsigned long)(idle_after-idle_before));
    drawerlog_bench_print(line); vTaskDelay(ticks(100));
    mode = QUEUE; unsigned accepted = 0, lost = 0; xTaskNotifyGive(low);
    for (uint32_t i = 0; i < 64; ++i) { if (xQueueSend(queue, &i, 0) == pdPASS) ++accepted; else ++lost; }
    uint32_t value = 64, start = measure_us();
    BaseType_t timeout_result = xQueueSend(queue, &value, 1);
    uint32_t wait = measure_us() - start;
    vTaskDelay(ticks(1000));
    snprintf(line, sizeof(line), "BENCH QUEUE capacity=4 attempts=64 accepted=%u lost=%u consumed=%lu timeout_result=%ld timeout_us=%lu\r\n", accepted, lost, (unsigned long)consumed, (long)timeout_result, (unsigned long)wait);
    drawerlog_bench_print(line);
#endif
    drawerlog_bench_print("BENCH DONE\r\n");
    for (;;) vTaskDelay(ticks(1000));
}
void drawerlog_bench_start(void)
{
    mutex = xSemaphoreCreateMutexStatic(&mutex_cb);
    binary = xSemaphoreCreateBinaryStatic(&binary_cb); xSemaphoreGive(binary);
    queue = xQueueCreateStatic(4, sizeof(uint32_t), queue_data, &queue_cb);
    high = xTaskCreateStatic(high_task, "high", 192, NULL, 4, high_stack, &high_cb);
    medium = xTaskCreateStatic(medium_task, "medium", 96, NULL, 3, medium_stack, &medium_cb);
    low = xTaskCreateStatic(low_task, "low", 128, NULL, 2, low_stack, &low_cb);
    control = xTaskCreateStatic(control_task, "control", 192, NULL, 1, control_stack, &control_cb);
    configASSERT(mutex && binary && queue && high && medium && low && control);
    /* Initialization already runs on the UART PSP stack. */
    vTaskSuspend(NULL); drawerlog_fatal("bench-initializer-resumed");
}
