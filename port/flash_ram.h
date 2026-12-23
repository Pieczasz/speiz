/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_FLASH_RAM_H
#define SPEIZ_FLASH_RAM_H

#include "speiz.h"

#include <stdbool.h>

typedef struct speiz_flash_ram {
  uint8_t *mem;
  uint32_t block_size;
  uint32_t block_count;
  uint16_t prog_size;

  bool strict; /* one write per unit between erases, like STM32F1, G0 and L4 */

  uint32_t prog_calls;
  uint32_t prog_bytes;
  uint32_t erase_calls;

  bool powered;
  bool cut_armed;
  uint32_t units_until_cut;

  bool read_error_armed;
  uint32_t reads_until_error;
} speiz_flash_ram_t;

void speiz_flash_ram_init(speiz_flash_ram_t *ram, speiz_flash_t *flash, uint8_t *mem,
                          uint32_t block_size, uint32_t block_count, uint16_t prog_size);

/* One program unit or one block erase counts as one unit of work. */
void speiz_flash_ram_cut_power_after(speiz_flash_ram_t *ram, uint32_t units);

void speiz_flash_ram_power_on(speiz_flash_ram_t *ram);

/* After `reads` more reads, one read fails. */
void speiz_flash_ram_fail_read_after(speiz_flash_ram_t *ram, uint32_t reads);

#endif
