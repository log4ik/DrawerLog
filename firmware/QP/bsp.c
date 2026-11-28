#include "product.h"
#include "board.h"
#include "sd_stream.h"
#include <stdio.h>
#include "qsafe.h"
static bool scheduler_running, hal_timer_active;
/* Diagnostic output avoids libc and kernel calls after a Cortex-M0+ fault. */
static void fault_text(const char *text) {
    while (*text) {
        while (!(USART2->ISR & UART_FLAG_TXE)) {
        }
        USART2->TDR = (uint8_t)*text++;
    }
}
static void fault_hex(const char *name, uint32_t value) {
    fault_text(name);
    for (int shift = 28; shift >= 0; shift -= 4) {
        while (!(USART2->ISR & UART_FLAG_TXE)) {
        }
        USART2->TDR = (uint8_t)"0123456789abcdef"[(value >> shift) & 15U];
    }
}
__attribute__((used, externally_visible, noreturn, noinline)) void
drawerlog_fault_dump(const uint32_t *frame, uint32_t exception_return) {
    __disable_irq();
    GPIOA->BSRR = GPIO_PIN_12;
    USART2->CR1 &= ~(USART_CR1_TXEIE_TXFNFIE | USART_CR1_TCIE);
    fault_text("\r\nFATAL hardfault");
    fault_hex(" exc=", exception_return);
    fault_hex(" psp=", __get_PSP());
    fault_hex(" msp=", __get_MSP());
    uintptr_t address = (uintptr_t)frame;
    if (address >= 0x20000000U && address <= 0x20003000U - 32U) {
        fault_hex(" r0=", frame[0]);
        fault_hex(" r1=", frame[1]);
        fault_hex(" r2=", frame[2]);
        fault_hex(" r3=", frame[3]);
        fault_hex(" r12=", frame[4]);
        fault_hex(" lr=", frame[5]);
        fault_hex(" pc=", frame[6]);
        fault_hex(" xpsr=", frame[7]);
    } else
        fault_text(" bad_frame=1");
    fault_text("\r\n");
    for (;;) {
    }
}
__attribute__((naked)) void HardFault_Handler(void) {
    __asm volatile("mov r1, lr\n"
                   "movs r2, #4\n"
                   "tst r1, r2\n"
                   "beq 1f\n"
                   "mrs r0, psp\n"
                   "b 2f\n"
                   "1: mrs r0, msp\n"
                   "2: b drawerlog_fault_dump\n" ::
                       : "memory");
}

void drawerlog_fatal(const char *kind) {
    __disable_irq();
    GPIOA->BSRR = GPIO_PIN_12;
    const char *prefix = "\r\nFATAL ";
    for (unsigned part = 0; part < 3; ++part) {
        const char *p = part == 0 ? prefix : part == 1 ? kind : "\r\n";
        while (*p) {
            while (!(USART2->ISR & UART_FLAG_TXE)) {
            }
            USART2->TDR = (uint8_t)*p++;
        }
    }
    for (;;) {
    }
}
void vApplicationStackOverflowHook(TaskHandle_t task, char *name) {
    (void)task;
    __disable_irq();
    GPIOA->BSRR = GPIO_PIN_12;
    for (unsigned part = 0; part < 3; ++part) {
        const char *p = part == 0 ? "\r\nFATAL stack-overflow task=" : part == 1 ? name : "\r\n";
        while (*p) {
            while (!(USART2->ISR & UART_FLAG_TXE)) {
            }
            USART2->TDR = (uint8_t)*p++;
        }
    }
    for (;;) {
    }
}
void vApplicationMallocFailedHook(void) { drawerlog_fatal("heap-exhausted"); }
void vApplicationGetIdleTaskMemory(StaticTask_t **cb, StackType_t **stack,
                                   configSTACK_DEPTH_TYPE *depth) {
    static StaticTask_t idle;
    static StackType_t stack_words[64];
    *cb = &idle;
    *stack = stack_words;
    *depth = 64;
}
void drawerlog_switch(void *task) {
    unsigned id = task == Contact->thread   ? 1
                  : task == Sensor->thread  ? 2
                  : task == Console->thread ? 3
                  : task == Storage->thread ? 4
                                            : 0;
    GPIOA->BSRR = ((7U ^ id) << 24) | (id << 8);
}
void drawerlog_tick_marker(int high) { GPIOA->BSRR = 1U << (11 + (high ? 0 : 16)); }
extern void FreeRTOS_Tick_Handler(void);
void SysTick_Handler(void) {
    if (!scheduler_running) {
        if (!hal_timer_active)
            HAL_IncTick();
        return;
    }
    drawerlog_tick_marker(1);
    FreeRTOS_Tick_Handler();
    drawerlog_tick_marker(0);
}
void drawerlog_hal_timer_start(void) {
    __HAL_RCC_TIM3_CLK_ENABLE();
    TIM3->PSC = 47;
    TIM3->ARR = 999;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->SR = 0;
    TIM3->DIER = TIM_DIER_UIE;
    HAL_NVIC_SetPriority(TIM3_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(TIM3_IRQn);
    hal_timer_active = true;
    TIM3->CR1 = TIM_CR1_CEN;
}
void TIM3_IRQHandler(void) {
    if (TIM3->SR & TIM_SR_UIF) {
        TIM3->SR = 0;
        HAL_IncTick();
    }
}
uint32_t now_ms(void) { return HAL_GetTick(); }
static bool spi_pending;
/* One physical sector at a time. Storage owns the buffer until completion.
 * RXNE advances the wire even when a higher-priority actor has the CPU. */
static uint8_t *sector_data;
static volatile unsigned sector_index;
enum sector_state { SECTOR_IDLE, SECTOR_ACTIVE, SECTOR_COMPLETE };
static volatile enum sector_state sector_state;
static bool sector_write;
static void sd_select(bool active) {
    if (!active) {
        SPI1->CR2 &= ~SPI_CR2_RXNEIE;
        sector_state = SECTOR_IDLE;
    }
    GPIOA->BSRR = active ? GPIO_PIN_4 << 16 : GPIO_PIN_4;
}
static uint8_t sector_tx(unsigned i) {
    return sector_write && i < sizeof(archive_entry_t) ? sector_data[i] : 0xffU;
}
static bool spi_sector(bool write, archive_entry_t *entry) {
    enum sector_state state = sector_state;
    if (state == SECTOR_COMPLETE) {
        sector_state = SECTOR_IDLE;
        return true;
    }
    if (state == SECTOR_IDLE && (SPI1->SR & SPI_SR_TXE)) {
        sector_data = (uint8_t *)entry;
        sector_write = write;
        sector_index = 0;
        sector_state = SECTOR_ACTIVE;
        __DMB();
        *(volatile uint8_t *)&SPI1->DR = sector_tx(0);
        SPI1->CR2 |= SPI_CR2_RXNEIE;
    }
    return false;
}
void SPI1_IRQHandler(void) {
    if (sector_state != SECTOR_ACTIVE || !(SPI1->CR2 & SPI_CR2_RXNEIE) || !(SPI1->SR & SPI_SR_RXNE))
        return;
    uint8_t rx = *(volatile uint8_t *)&SPI1->DR;
    unsigned i = sector_index;
    if (!sector_write && i < sizeof(archive_entry_t))
        sector_data[i] = rx;
    sector_index = ++i;
    if (i < 512) {
        *(volatile uint8_t *)&SPI1->DR = sector_tx(i);
    } else {
        SPI1->CR2 &= ~SPI_CR2_RXNEIE;
        __DMB();
        sector_state = SECTOR_COMPLETE;
    }
}
static bool spi_byte(uint8_t tx, uint8_t *rx) {
    if (!spi_pending) {
        if (!(SPI1->SR & SPI_SR_TXE))
            return false;
        *(volatile uint8_t *)&SPI1->DR = tx;
        spi_pending = true;
    }
    if (!(SPI1->SR & SPI_SR_RXNE))
        return false;
    *rx = *(volatile uint8_t *)&SPI1->DR;
    spi_pending = false;
    return true;
}
static void spi_fast(void) {
    SPI1->CR1 &= ~SPI_CR1_SPE;
    SPI1->CR1 = (SPI1->CR1 & ~SPI_CR1_BR) | SPI_CR1_BR_1;
    SPI1->CR1 |= SPI_CR1_SPE;
}
void sd_board_init(sd_stream_t *s) {
    __HAL_RCC_SPI1_CLK_ENABLE();
    GPIO_InitTypeDef g = {.Pin = GPIO_PIN_4, .Mode = GPIO_MODE_OUTPUT_PP, .Speed = GPIO_SPEED_FREQ_HIGH};
    HAL_GPIO_Init(GPIOA, &g);
    sd_select(false);
    g.Pin = GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5;
    g.Mode = GPIO_MODE_AF_PP;
    g.Alternate = GPIO_AF0_SPI1;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOB, &g);
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_BR;
    SPI1->CR2 = SPI_CR2_FRXTH | SPI_CR2_DS_2 | SPI_CR2_DS_1 | SPI_CR2_DS_0;
    SPI1->CR1 |= SPI_CR1_SPE;
    s->byte = spi_byte;
    s->select = sd_select;
    s->fast = spi_fast;
    s->sector = spi_sector;
    HAL_NVIC_SetPriority(SPI1_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(SPI1_IRQn);
}
bool board_contact(void) { return (GPIOA->IDR & CONTACT_PIN) == 0; }
void archive_marker(bool active) { GPIOB->BSRR = active ? GPIO_PIN_2 : GPIO_PIN_2 << 16; }
void board_indicator(bool open, bool alarm) {
    GPIOB->BSRR = open ? GPIO_PIN_1 : GPIO_PIN_1 << 16;
    HAL_GPIO_WritePin(Led_GPIO_Port, Led_Pin, open || alarm ? GPIO_PIN_SET : GPIO_PIN_RESET);
}
void board_adc_start(void) {
    ADC_MARKER_PORT->BSRR = ADC_MARKER_PIN;
    if ((ADC1->ISR & ADC_ISR_ADRDY) && !(ADC1->CR & ADC_CR_ADSTART)) {
        ADC1->ISR = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR;
        ADC1->CR |= ADC_CR_ADSTART;
    }
}
bool board_adc_read(uint16_t *value) {
    if (!(ADC1->ISR & ADC_ISR_EOC))
        return false;
    *value = ADC1->DR;
    return true;
}
void board_adc_end(void) { ADC_MARKER_PORT->BSRR = ADC_MARKER_PIN << 16; }

uint32_t rx_lost, uart_errors, uart_ore;
static const char *tx_cursor;
static unsigned tx_left;
static QEvt const tx_done = QEVT_INITIALIZER(TX_DONE);
void tx_start(const char *data, unsigned length) {
    tx_cursor = data;
    tx_left = length;
    USART2->CR1 |= USART_CR1_TXEIE_TXFNFIE;
}
void board_enable_uart(void) {
    HAL_NVIC_SetPriority(USART2_IRQn, 3, 0);
    USART2->ICR = USART_ICR_PECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_ORECF;
    USART2->CR3 |= USART_CR3_EIE;
    USART2->CR1 |= USART_CR1_RXNEIE_RXFNEIE;
    HAL_NVIC_EnableIRQ(USART2_IRQn);
}
void drawerlog_uart_irq(void) {
    BaseType_t woken = pdFALSE;
    uint32_t status = USART2->ISR;
    if (status & USART_ISR_RXNE_RXFNE) {
        uint8_t c = USART2->RDR;
        Notice *e;
        Q_NEW_X_FROM_ISR(e, Notice, 4, RX);
        if (e) {
            e->a = c;
            e->b = HAL_GetTick();
            if (!QACTIVE_POST_X_FROM_ISR(Console, &e->super, 4, &woken, 0))
                ++rx_lost;
        } else
            ++rx_lost;
    }
    unsigned errors = status & (USART_ISR_PE | USART_ISR_FE | USART_ISR_NE | USART_ISR_ORE);
    if (errors) {
        ++uart_errors;
        if (errors & USART_ISR_ORE)
            ++uart_ore;
        USART2->ICR = errors;
    }
    if ((status & UART_FLAG_TXE) && (USART2->CR1 & USART_CR1_TXEIE_TXFNFIE)) {
        USART2->TDR = (uint8_t)*tx_cursor++;
        if (--tx_left == 0) {
            USART2->CR1 &= ~USART_CR1_TXEIE_TXFNFIE;
            QACTIVE_POST_FROM_ISR(Console, &tx_done, &woken, 0);
        }
    }
    portYIELD_FROM_ISR(woken);
}

static QF_MPOOL_EL(Notice) notices[20];
static QF_MPOOL_EL(Payload) payloads[10];
void notice(QActive *ao, unsigned sig, uint32_t a, uint32_t b) {
    Notice *n = Q_NEW(Notice, sig);
    n->a = a;
    n->b = b;
    QACTIVE_POST(ao, &n->super, 0);
}
uint32_t sample_drops, snapshot_drops;
void payload(QActive *ao, unsigned sig, const drawer_record_t *r, uint32_t a, uint32_t b) {
    uint32_t *drops = sig == SAMPLE ? &sample_drops : sig == SNAPSHOT ? &snapshot_drops : NULL;
    /* Reserve two blocks and two queue slots for durable records and protocol replies. */
    Payload *n = drops ? Q_NEW_X(Payload, 2U, sig) : Q_NEW(Payload, sig);
    if (n == NULL) {
        ++*drops;
        return;
    }
    n->row = *r;
    n->a = a;
    n->b = b;
    if (drops) {
        if (!QACTIVE_POST_X(ao, &n->super, 2U, 0))
            ++*drops;
    } else {
        QACTIVE_POST(ao, &n->super, 0);
    }
}
void more(QActive *ao) {
    static QEvt const slice = QEVT_INITIALIZER(SLICE);
    QACTIVE_POST(ao, &slice, 0);
}
void vApplicationTickHook(void) {
    BaseType_t woken = pdFALSE;
    QTIMEEVT_TICK_FROM_ISR(0, &woken, 0);
    portYIELD_FROM_ISR(woken);
}
void QF_onStartup(void) { scheduler_running = true; }
void QF_onCleanup(void) {}
Q_NORETURN Q_onError(char const *const module, int_t const id) {
    __disable_irq();
    fault_text("\r\nQP_ERROR ");
    fault_text(module);
    fault_hex(" id=", id);
    drawerlog_fatal("qp-contract");
    for (;;) {
    }
}
#define START(who, label, priority, slots, words)                                                       \
    do {                                                                                                \
        static QEvtPtr queue[slots];                                                                    \
        static StackType_t stack[words];                                                                \
        QActive_setAttr(who, TASK_NAME_ATTR, label);                                                    \
        QActive_start(who, priority, queue, slots, stack, sizeof(stack), 0);                            \
    } while (0)
void drawerlog_rtos_start(void) {
    __HAL_RCC_TIM14_CLK_ENABLE();
    TIM14->PSC = 47;
    TIM14->ARR = 65535;
    TIM14->EGR = TIM_EGR_UG;
    TIM14->CR1 = TIM_CR1_CEN;
    drawerlog_hal_timer_start();
    measure_init();
    GPIO_InitTypeDef pins = {.Pin = GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11 |
                                    GPIO_PIN_12,
                             .Mode = GPIO_MODE_OUTPUT_PP,
                             .Speed = GPIO_SPEED_FREQ_HIGH};
    HAL_GPIO_Init(GPIOA, &pins);
    pins.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2;
    HAL_GPIO_Init(GPIOB, &pins);
    ADC1->CR |= ADC_CR_ADEN;
    QF_init();
    QF_poolInit(notices, sizeof(notices), sizeof(notices[0]));
    QF_poolInit(payloads, sizeof(payloads), sizeof(payloads[0]));
    contact_ctor();
    sensor_ctor();
    storage_ctor();
    console_ctor();
    START(Contact, "contact", 4, 12, 152);
    START(Console, "uart", 3, 20, 288);
    START(Sensor, "imu", 2, 8, 128);
    START(Storage, "archive", 1, 12, 144);
    (void)QF_run();
    drawerlog_fatal("scheduler-returned");
}
