#include "lane_flash.h"
#include "main.h"
#define JOURNAL_BASE 0x08007000U
static bool flash_read(void *ctx,unsigned offset,uint8_t *data,size_t n)
{
    (void)ctx;
    if (offset+n>JOURNAL_BYTES) return false;
    const volatile uint8_t *src=(const volatile uint8_t *)(JOURNAL_BASE+offset);
    for (size_t i=0;i<n;++i) data[i]=src[i];
    return true;
}
static bool flash_program(void *ctx,unsigned offset,const uint8_t *data,size_t n)
{
    (void)ctx;
    if (offset+n>JOURNAL_BYTES || n!=8U || offset%8U) return false;
    uint64_t value=0;
    for (unsigned i=0;i<8;++i) value|=(uint64_t)data[i]<<(8U*i);
    if (HAL_FLASH_Unlock()!=HAL_OK) return false;
    HAL_StatusTypeDef rc=HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD,JOURNAL_BASE+offset,value);
    (void)HAL_FLASH_Lock();
    if (rc!=HAL_OK) return false;
    uint8_t check[8]; flash_read(NULL,offset,check,8);
    for (unsigned i=0;i<8;++i) if (check[i]!=data[i]) return false;
    return true;
}
JournalIO lane_flash_io(void) { return (JournalIO){NULL,flash_read,flash_program}; }
bool lane_flash_erase(void)
{
    FLASH_EraseInitTypeDef er={.TypeErase=FLASH_TYPEERASE_PAGES,.Page=14,.NbPages=2};
    uint32_t error;
    if (HAL_FLASH_Unlock()!=HAL_OK) return false;
    HAL_StatusTypeDef rc=HAL_FLASHEx_Erase(&er,&error);
    (void)HAL_FLASH_Lock();
    if (rc!=HAL_OK) return false;
    const volatile uint8_t *p=(const volatile uint8_t *)JOURNAL_BASE;
    for (unsigned i=0;i<JOURNAL_BYTES;++i) if (p[i]!=0xffU) return false;
    return true;
}
