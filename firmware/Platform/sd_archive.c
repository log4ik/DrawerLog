/* Experimental Wokwi SD backend. Dedicated raw SD image; not STM32 internal flash. */
#include "flash_archive.h"
#include "main.h"
#include <string.h>
static uint8_t block[512], pending[64];
static bool ready, high_capacity;
static uint8_t xfer(uint8_t b) {
    unsigned n=1000000; while (!(SPI1->SR & SPI_SR_TXE) && --n) {}
    if (!n) { ready=false; return 0xff; }
    *(volatile uint8_t *)&SPI1->DR=b;
    n=1000000; while (!(SPI1->SR & SPI_SR_RXNE) && --n) {}
    if (!n) { ready=false; return 0xff; }
    return *(volatile uint8_t *)&SPI1->DR;
}
static void select_sd(bool yes) { GPIOA->BSRR=yes ? (GPIO_PIN_4<<16) : GPIO_PIN_4; }
static void deselect(void) { select_sd(false); (void)xfer(0xff); }
static uint8_t cmd(uint8_t command,uint32_t arg,uint8_t crc) {
    deselect(); select_sd(true); (void)xfer(0xff);
    xfer(0x40|command); xfer(arg>>24); xfer(arg>>16); xfer(arg>>8); xfer(arg); xfer(crc);
    for(unsigned i=0;i<16;++i) {uint8_t r=xfer(0xff);if(!(r&0x80))return r;} return 0xff;
}
static bool sd_init(void) {
    __HAL_RCC_GPIOA_CLK_ENABLE(); __HAL_RCC_GPIOB_CLK_ENABLE(); __HAL_RCC_SPI1_CLK_ENABLE();
    GPIO_InitTypeDef g={0};g.Pin=GPIO_PIN_4;g.Mode=GPIO_MODE_OUTPUT_PP;g.Speed=GPIO_SPEED_FREQ_HIGH;HAL_GPIO_Init(GPIOA,&g);select_sd(false);
    g.Pin=GPIO_PIN_3|GPIO_PIN_4|GPIO_PIN_5;g.Mode=GPIO_MODE_AF_PP;g.Alternate=GPIO_AF0_SPI1;g.Pull=GPIO_PULLUP;HAL_GPIO_Init(GPIOB,&g);
    SPI1->CR1=SPI_CR1_MSTR|SPI_CR1_SSM|SPI_CR1_SSI|SPI_CR1_BR; SPI1->CR2=SPI_CR2_FRXTH|SPI_CR2_DS_2|SPI_CR2_DS_1|SPI_CR2_DS_0; SPI1->CR1|=SPI_CR1_SPE;
    ready=true; for(unsigned i=0;i<10;++i)xfer(0xff);
    if(cmd(0,0,0x95)!=1) return ready=false;
    if(cmd(8,0x1aa,0x87)!=1) return ready=false;
    uint8_t r7[4];for(unsigned i=0;i<4;++i)r7[i]=xfer(0xff);if(r7[2]!=1||r7[3]!=0xaa)return ready=false;
    unsigned tries;for(tries=0;tries<2000;++tries){if(cmd(55,0,1)>1)return ready=false;if(cmd(41,0x40000000,1)==0)break;}
    if(tries==2000||cmd(58,0,1)!=0)return ready=false;
    uint8_t ocr=xfer(0xff);for(unsigned i=0;i<3;++i)xfer(0xff);high_capacity=(ocr&0x40)!=0;deselect();
    SPI1->CR1 &= ~SPI_CR1_SPE; SPI1->CR1=(SPI1->CR1 & ~SPI_CR1_BR)|SPI_CR1_BR_1;SPI1->CR1|=SPI_CR1_SPE;
    return ready;
}
static uint32_t address(unsigned sector){return high_capacity?sector:sector*512U;}
static bool read_block(unsigned sector) {
    if(!ready || cmd(17,address(sector),1)!=0){deselect();return false;}
    unsigned i;for(i=0;i<100000;++i)if(xfer(0xff)==0xfe)break;
    if(i==100000){deselect();return false;}
    for (i=0;i<512;++i) block[i]=xfer(0xff);
    xfer(0xff);xfer(0xff);deselect();return ready;
}
static bool write_block(unsigned sector) {
    if(!ready || cmd(24,address(sector),1)!=0){deselect();return false;}
    xfer(0xfe);for(unsigned i=0;i<512;++i)xfer(block[i]);xfer(0xff);xfer(0xff);
    if((xfer(0xff)&0x1f)!=5){deselect();return false;}
    unsigned i;for(i=0;i<100000;++i)if(xfer(0xff)==0xff)break;deselect();return ready&&i<100000;
}
static void read_slot(void *ctx,unsigned slot,archive_entry_t *e){(void)ctx;if(slot>=64||!read_block(slot)){memset(e,0,sizeof(*e));return;}memcpy(e,block,64);}
static bool erase_page(void *ctx,unsigned page){(void)ctx;if(page>1||!ready)return false;for(unsigned s=page*32;s<(page+1)*32;++s){memset(block,0xff,sizeof(block));if(!write_block(s)||!read_block(s))return false;for(unsigned i=0;i<512;++i)if(block[i]!=0xff)return false;}return true;}
static bool program_pair(void *ctx,unsigned slot,unsigned pair,const uint32_t *words){
    (void)ctx;if(!ready||slot>=64||pair>=8)return false;
    if(pair==0){if(!read_block(slot))return false;for(unsigned i=0;i<512;++i)if(block[i]!=0xff)return false;memset(pending,0xff,sizeof(pending));}
    memcpy(pending+pair*8,words,8);if(pair<7)return true;
    memset(block,0xff,sizeof(block));memcpy(block,pending,64);if(!write_block(slot)||!read_block(slot))return false;return memcmp(block,pending,64)==0;
}
archive_io_t flash_archive_io(void){(void)sd_init();return (archive_io_t){0,read_slot,erase_page,program_pair};}
