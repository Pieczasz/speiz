/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_FLASH_H
#define SPEIZ_FLASH_H

#include "speiz.h"

#define SPEIZ_FLASH_PART_SIZE 32u

/* Reads from `off` to `end`, but at most one part. Returns how many bytes were read, 0 if nothing
 * is left, or -1 if the flash cannot be read. */
int speiz_flash_read_part(const speiz_flash_t *flash, uint32_t block, uint32_t off, uint32_t end,
                          uint8_t part[SPEIZ_FLASH_PART_SIZE]);

/* `end` becomes the offset behind the last byte in the block that is not erased, but at least
 * `off`. Returns 0, or -1 if the flash cannot be read. */
int speiz_flash_find_end(const speiz_flash_t *flash, uint32_t block, uint32_t off, uint32_t *end);

#endif
