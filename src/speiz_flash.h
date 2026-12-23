/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_FLASH_H
#define SPEIZ_FLASH_H

#include "speiz.h"

/* Writes and reads the bytes back. Returns 0 only if the flash really holds them. */
int speiz_flash_write(const speiz_flash_t *flash, uint32_t block, uint32_t off, const uint8_t *data,
                      uint32_t len);

#endif
