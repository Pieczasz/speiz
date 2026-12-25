/* SPDX-License-Identifier: MIT */
#include "speiz_flash.h"

#include "speiz_bytes.h"

#include <string.h>

#define BUFFER_SIZE 32u

int speiz_flash_write(const speiz_flash_t *flash, uint32_t block, uint32_t off, const uint8_t *data,
                      uint32_t len) {
  uint8_t stored[BUFFER_SIZE];

  if (flash->prog(flash->ctx, block, off, data, len) != 0) {
    return SPEIZ_FLASH_WRITE_FAILED;
  }

  while (len > 0) {
    uint32_t part = len < sizeof stored ? len : sizeof stored;
    if (flash->read(flash->ctx, block, off, stored, part) != 0) {
      return -1;
    }
    if (memcmp(stored, data, part) != 0) {
      return SPEIZ_FLASH_WRITE_FAILED;
    }
    off += part;
    data += part;
    len -= part;
  }
  return 0;
}

int speiz_flash_is_erased(const speiz_flash_t *flash, uint32_t block, uint32_t off) {
  uint8_t stored[BUFFER_SIZE];

  while (off < flash->block_size) {
    uint32_t left = flash->block_size - off;
    uint32_t part = left < sizeof stored ? left : sizeof stored;
    if (flash->read(flash->ctx, block, off, stored, part) != 0) {
      return -1;
    }
    if (!is_erased(stored, part)) {
      return 0;
    }
    off += part;
  }
  return 1;
}
