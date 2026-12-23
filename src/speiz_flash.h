/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_FLASH_H
#define SPEIZ_FLASH_H

#include "speiz.h"

#include <stdbool.h>

/* Writes and reads the bytes back. Returns 0 only if the flash really holds them. */
int speiz_flash_write(const speiz_flash_t *flash, uint32_t block, uint32_t off, const uint8_t *data,
                      uint32_t len);

/* Checks everything from `off` to the end of the block. Returns 0, or -1 if it cannot be read. */
int speiz_flash_check_erased(const speiz_flash_t *flash, uint32_t block, uint32_t off,
                             bool *erased);

#endif
