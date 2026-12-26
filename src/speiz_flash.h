/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_FLASH_H
#define SPEIZ_FLASH_H

#include "speiz.h"

#define SPEIZ_FLASH_PART_SIZE 32u

/* Returns how many bytes were read, 0 if nothing is left before `end`, or -1. */
int speiz_flash_read_part(const speiz_flash_t *flash, uint32_t block, uint32_t off, uint32_t end,
                          uint8_t part[SPEIZ_FLASH_PART_SIZE]);

/* `end` is set behind the last byte that is not erased. Returns 0, or -1. */
int speiz_flash_find_end(const speiz_flash_t *flash, uint32_t block, uint32_t off, uint32_t *end);

#endif
