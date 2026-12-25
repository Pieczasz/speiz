/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_FLASH_H
#define SPEIZ_FLASH_H

#include "speiz.h"

#define SPEIZ_FLASH_WRITE_FAILED 1

/* Writes and reads the bytes back. Returns 0 only if the flash really holds them,
 * SPEIZ_FLASH_WRITE_FAILED if it does not, or -1 if they cannot be read back. */
int speiz_flash_write(const speiz_flash_t *flash, uint32_t block, uint32_t off, const uint8_t *data,
                      uint32_t len);

/* Checks everything from `off` to the end of the block. Returns 1 if it is erased, 0 if not, -1 if
 * it cannot be read. */
int speiz_flash_is_erased(const speiz_flash_t *flash, uint32_t block, uint32_t off);

#endif
