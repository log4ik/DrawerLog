#include "flash_archive.h"
#include "main.h"
#include <string.h>
#define ARCHIVE_BASE 0x08007000U
static void read_slot(void *ctx, unsigned slot, archive_entry_t *e)
{
    (void)ctx;
    memcpy(e, (const void *)(ARCHIVE_BASE + slot * 64U), sizeof(*e));
}
static bool erase_page(void *ctx, unsigned page)
{
    (void)ctx;
    if (page > 1 || HAL_FLASH_Unlock() != HAL_OK) return false;
    FLASH_EraseInitTypeDef spec = {.TypeErase = FLASH_TYPEERASE_PAGES,
        .Page = 14U + page, .NbPages = 1};
    uint32_t failed_page;
    HAL_StatusTypeDef result = HAL_FLASHEx_Erase(&spec, &failed_page);
    HAL_FLASH_Lock();
    if (result != HAL_OK) return false;
    const volatile uint32_t *p = (const volatile uint32_t *)(ARCHIVE_BASE + page * 2048U);
    for (unsigned i = 0; i < 512; ++i) if (p[i] != UINT32_MAX) return false;
    return true;
}
static bool program_pair(void *ctx, unsigned slot, unsigned pair, const uint32_t *words)
{
    (void)ctx;
    if (slot > 63 || pair > 7 || HAL_FLASH_Unlock() != HAL_OK) return false;
    uint32_t address = ARCHIVE_BASE + slot * 64U + pair * 8U;
    uint64_t value = words[0] | ((uint64_t)words[1] << 32);
    HAL_StatusTypeDef result = HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, address, value);
    HAL_FLASH_Lock();
    const volatile uint32_t *p = (const volatile uint32_t *)address;
    return result == HAL_OK && p[0] == words[0] && p[1] == words[1];
}
archive_io_t flash_archive_io(void)
{
    return (archive_io_t){0, read_slot, erase_page, program_pair};
}
