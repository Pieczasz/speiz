/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_FLASH_RAM_H
#define SPEIZ_FLASH_RAM_H

#include "speiz.h"

#include <stdbool.h>

typedef enum speiz_flash_ram_fault {
  SPEIZ_FLASH_RAM_ERASE_FAILS,
  SPEIZ_FLASH_RAM_ERASE_DOES_NOTHING,
  SPEIZ_FLASH_RAM_PROG_FAILS,
  SPEIZ_FLASH_RAM_PROG_STORES_A_WRONG_BIT,
  SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START, /* only writes at offset 0 work */
} speiz_flash_ram_fault_t;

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
  uint32_t tear_random; /* 0 when a cut leaves the unit in progress untouched */

  bool read_error_armed;
  uint32_t reads_until_error;

  bool silence_armed;
  uint32_t reads_until_silence;
  uint8_t silent_byte;   /* what is read then */
  bool hears_in_silence; /* only the wire back is broken, so it still writes and erases */

  int last_error; /* only 0 means success, so errors are 1 and -1 in turn */

  uint32_t broken_blocks;
  speiz_flash_ram_fault_t fault;
} speiz_flash_ram_t;

void speiz_flash_ram_init(speiz_flash_ram_t *ram, speiz_flash_t *flash, uint8_t *mem,
                          uint32_t block_size, uint32_t block_count, uint16_t prog_size);

/* One program unit or one block erase counts as one unit of work. */
void speiz_flash_ram_cut_power_after(speiz_flash_ram_t *ram, uint32_t units);

/* From now on a cut leaves the unit or block in progress half finished, with random bits. */
void speiz_flash_ram_tear_on_cut(speiz_flash_ram_t *ram, uint32_t seed);

void speiz_flash_ram_power_on(speiz_flash_ram_t *ram);

/* After `reads` more reads, one read fails. */
void speiz_flash_ram_fail_read_after(speiz_flash_ram_t *ram, uint32_t reads);

/* After `reads` more reads the chip does not answer, until `silence_armed` is false again. Nobody
 * notices, because there is no error. */
void speiz_flash_ram_go_silent_after(speiz_flash_ram_t *ram, uint32_t reads);

/* Bit n of `blocks` breaks block n. Only the first 32 blocks can be broken. */
void speiz_flash_ram_break_blocks(speiz_flash_ram_t *ram, uint32_t blocks,
                                  speiz_flash_ram_fault_t fault);

#endif
