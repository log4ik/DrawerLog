#ifndef DRAWERLOG_FREERTOS_CONFIG_H
#define DRAWERLOG_FREERTOS_CONFIG_H
#include <stdint.h>
#define configENABLE_MPU 0
#define configUSE_PREEMPTION 1
#define configUSE_TIME_SLICING 1
#define configCPU_CLOCK_HZ 48000000UL
#ifndef DRAWERLOG_TICK_HZ
#define DRAWERLOG_TICK_HZ 1000
#endif
#define configTICK_RATE_HZ DRAWERLOG_TICK_HZ
#define configMAX_PRIORITIES 6
#define configMINIMAL_STACK_SIZE 64
#define configMAX_TASK_NAME_LEN 12
#define configTICK_TYPE_WIDTH_IN_BITS TICK_TYPE_WIDTH_32_BITS
#define configIDLE_SHOULD_YIELD 1
#define configSUPPORT_STATIC_ALLOCATION 1
#ifdef DRAWERLOG_BENCH
#define configSUPPORT_DYNAMIC_ALLOCATION 1
#else
#define configSUPPORT_DYNAMIC_ALLOCATION 0
#endif
#ifndef DRAWERLOG_HEAP_BYTES
#define DRAWERLOG_HEAP_BYTES 128
#endif
#ifdef DRAWERLOG_BENCH
#define configTOTAL_HEAP_SIZE DRAWERLOG_HEAP_BYTES
#else
#define configTOTAL_HEAP_SIZE 0
#endif
#define configUSE_MUTEXES 1
#define configUSE_RECURSIVE_MUTEXES 0
#define configUSE_COUNTING_SEMAPHORES 0
#define configUSE_TASK_NOTIFICATIONS 1
#define configUSE_TIMERS 0
#define configUSE_TRACE_FACILITY 1
#define configGENERATE_RUN_TIME_STATS 1
#define configUSE_STATS_FORMATTING_FUNCTIONS 0
#define configUSE_MALLOC_FAILED_HOOK 1
#ifndef DRAWERLOG_STACK_CHECK
#define DRAWERLOG_STACK_CHECK 2
#endif
#define configCHECK_FOR_STACK_OVERFLOW DRAWERLOG_STACK_CHECK
#define configUSE_TICK_HOOK 1
#define configUSE_IDLE_HOOK 0
#define INCLUDE_vTaskDelay 1
#define INCLUDE_xTaskDelayUntil 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_uxTaskPriorityGet 1
#define INCLUDE_vTaskPrioritySet 1
#define INCLUDE_xTaskGetCurrentTaskHandle 1
#define INCLUDE_xTaskGetIdleTaskHandle 1
#define INCLUDE_xTaskGetSchedulerState 1
#define INCLUDE_vTaskSuspend 1
#define configKERNEL_INTERRUPT_PRIORITY 255
void drawerlog_fatal(const char *kind);
uint32_t measure_us(void);
void drawerlog_switch(void *task);
void drawerlog_tick_marker(int high);
#define configASSERT(x) do { if (!(x)) drawerlog_fatal("assert"); } while (0)
#define portCONFIGURE_TIMER_FOR_RUN_TIME_STATS() ((void)0)
#define portGET_RUN_TIME_COUNTER_VALUE() measure_us()
void drawerlog_queue_peak(void *queue, unsigned count);
#define traceQUEUE_SEND(q) drawerlog_queue_peak(q,(q)->uxMessagesWaiting+1U)
#define traceQUEUE_SEND_FROM_ISR(q) traceQUEUE_SEND(q)
#define traceTASK_SWITCHED_IN() drawerlog_switch((void *)pxCurrentTCB)
#endif
