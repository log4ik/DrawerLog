/* Separate diagnostic firmware. Never included in the product super loop. */
#include "board.h"
#include "archive.h"
#include "flash_archive.h"
#include "measure.h"
#include <stdio.h>
#include <stdarg.h>

#ifndef DRAWERLOG_STORAGE_PROBE
#error This source belongs only to the storage diagnostic target
#endif
#define PROBE_ADDRESS 0x08007000U
static archive_t diagnostic_archive;
static drawer_t recovered;
static void output(const char *format, ...)
{
    char text[256]; va_list args;
    va_start(args, format); int n = vsnprintf(text, sizeof(text), format, args); va_end(args);
    if (n > 0 && n < (int)sizeof(text))
        (void)HAL_UART_Transmit(&huart2, (uint8_t *)text, (uint16_t)n, 1000U);
}
static void registers(const char *stage)
{
    output("REG stage=%s acr=%08lx sr=%08lx cr=%08lx hal_error=%08lx\r\n",stage,
        (unsigned long)FLASH->ACR,(unsigned long)FLASH->SR,(unsigned long)FLASH->CR,
        (unsigned long)HAL_FLASH_GetError());
}
/* Inspect every word of the selected 2 KiB page, not merely its first value. */
static unsigned scan(unsigned page, const char *stage)
{
    const volatile uint32_t *memory=(const volatile uint32_t *)(PROBE_ADDRESS+page*2048U);
    uint32_t first=UINT32_MAX,first_value=UINT32_MAX,crc=UINT32_MAX;
    unsigned different=0,zero=0;
    for (unsigned i=0;i<512;++i) {
        uint32_t word=memory[i];
        if (word!=UINT32_MAX) {
            if (!different) {first=PROBE_ADDRESS+page*2048U+i*4U;first_value=word;}
            ++different;
        }
        if (!word) ++zero;
        for (unsigned byte=0;byte<4;++byte) {
            crc^=(word>>(byte*8U))&255U;
            for (unsigned bit=0;bit<8;++bit)
                crc=(crc>>1)^((crc&1U)?0xedb88320U:0U);
        }
    }
    output("SCAN stage=%s page=%u words=512 non_ff=%u zero=%u first_bad_addr=%08lx first_bad_value=%08lx page_crc32=%08lx\r\n",
        stage,page,different,zero,(unsigned long)first,(unsigned long)first_value,(unsigned long)(crc^UINT32_MAX));
    return different;
}
static void recover(const char *stage)
{
    drawer_init(&recovered,HAL_GetTick());
    archive_open(&diagnostic_archive,flash_archive_io(),&recovered);
    output("RECOVER stage=%s count=%u last_seq=%lu rejected=%lu boot=%lu\r\n",stage,
        recovered.count,(unsigned long)recovered.sequence,(unsigned long)diagnostic_archive.rejected,
        (unsigned long)diagnostic_archive.boot);
}
static void exercise(void)
{
    registers("before_unlock");
    (void)scan(0,"before"); (void)scan(1,"before");
    recover("before_erase");
    HAL_StatusTypeDef unlocked=HAL_FLASH_Unlock();
    output("HAL operation=unlock status=%u\r\n",(unsigned)unlocked);
    registers("after_unlock");
    if (unlocked!=HAL_OK) {output("STOP reason=unlock_failed erase_not_run\r\n");return;}
    FLASH_EraseInitTypeDef spec={.TypeErase=FLASH_TYPEERASE_PAGES,.Page=14U,.NbPages=1U};
    uint32_t page_error=0xababababU,start_ms=HAL_GetTick();
    uint16_t before=(uint16_t)TIM14->CNT;
    HAL_GPIO_WritePin(GPIOB,GPIO_PIN_2,GPIO_PIN_SET);
    HAL_StatusTypeDef erased=HAL_FLASHEx_Erase(&spec,&page_error);
    uint16_t elapsed=(uint16_t)((uint16_t)TIM14->CNT-before);
    HAL_GPIO_WritePin(GPIOB,GPIO_PIN_2,GPIO_PIN_RESET);
    uint32_t duration_ms=HAL_GetTick()-start_ms;
    output("HAL operation=erase page=14 address=08007000 count=1 status=%u page_error=%08lx tick_delta_ms=%lu timer_low16_us=%u\r\n",
        (unsigned)erased,(unsigned long)page_error,(unsigned long)duration_ms,(unsigned)elapsed);
    registers("after_erase");
    HAL_StatusTypeDef locked=HAL_FLASH_Lock();
    output("HAL operation=lock status=%u\r\n",(unsigned)locked);
    registers("after_lock");
    unsigned non_ff=scan(0,"after_erase");
    if (erased!=HAL_OK || non_ff) {
        output("STOP reason=erase_not_verified program_skipped=1 crc_commit_not_run=1\r\n");return;
    }
    /* Exercise the product encoder/queue/backend after a verified erase only. */
    recover("verified_blank");
    drawer_record_t record={.seq=diagnostic_archive.last_seq+1U,.ms=HAL_GetTick(),
        .flags=EV_OPEN|EV_SHOCK,.open=true,.boot=diagnostic_archive.boot,
        .input={.adc=900,.adc_valid=true,.imu_valid=true,.imu={.ax=-2000,.az=1000}}};
    bool accepted=archive_enqueue(&diagnostic_archive,&record);
    for (unsigned step=0;step<10 && !diagnostic_archive.failed && diagnostic_archive.count;++step) {
        bool work=archive_step(&diagnostic_archive);
        output("ARCHIVE step=%u work=%u pair=%u committed=%lu errors=%lu failed=%u hal_error=%08lx\r\n",
            step,work,diagnostic_archive.pair,(unsigned long)diagnostic_archive.committed,
            (unsigned long)diagnostic_archive.errors,diagnostic_archive.failed,(unsigned long)HAL_FLASH_GetError());
        registers("archive_step");
    }
    output("ARCHIVE accepted=%u committed=%lu failed=%u\r\n",accepted,
        (unsigned long)diagnostic_archive.committed,diagnostic_archive.failed);
    recover("after_commit"); (void)scan(0,"after_commit");
}
void board_start(void)
{
    __HAL_RCC_TIM14_CLK_ENABLE();TIM14->PSC=47U;TIM14->ARR=65535U;
    TIM14->EGR=TIM_EGR_UG;TIM14->CR1=TIM_CR1_CEN;measure_init();
    GPIO_InitTypeDef pin={.Pin=GPIO_PIN_2,.Mode=GPIO_MODE_OUTPUT_PP,.Speed=GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_Init(GPIOB,&pin);
    output("DrawerLog STORAGE_ONLY_PROBE build=" BUILD_ID " mcu=STM32C031C6 product_baseline=83139f4ede5c48e1\r\n");
    output("NOTE diagnostic uses blocking UART; these timings are not S1/S2/S3 performance\r\n");
    exercise();
    output("READY commands=v:scan e:repeat_erase r:software_reset\r\n");
}
void board_step(void)
{
    uint8_t byte;
    if (!(USART2->ISR&USART_ISR_RXNE_RXFNE)) return;
    byte=(uint8_t)USART2->RDR;
    if (byte=='v') {registers("command_v");(void)scan(0,"command_v");(void)scan(1,"command_v");recover("command_v");}
    else if (byte=='e') exercise();
    else if (byte=='r') {output("RESET requested=software\r\n");NVIC_SystemReset();}
}
