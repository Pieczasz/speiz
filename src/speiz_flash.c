/* SPDX-License-Identifier: MIT */
#include "speiz_flash.h"

#include "speiz_bytes.h"

int speiz_flash_read_part(const speiz_flash_t *flash, uint32_t block, uint32_t off, uint32_t end,
                          uint8_t part[SPEIZ_FLASH_PART_SIZE]) {
  uint32_t size = end - off;

  if (size > SPEIZ_FLASH_PART_SIZE) {
    size = SPEIZ_FLASH_PART_SIZE;
  }
  if (size > 0 && flash->read(flash->ctx, block, off, part, size) != 0) {
    return -1;
  }
  return (int)size;
}

int speiz_flash_find_end(const speiz_flash_t *flash, uint32_t block, uint32_t off, uint32_t *end) {
  uint8_t part[SPEIZ_FLASH_PART_SIZE];
  int size;

  *end = off;
  while ((size = speiz_flash_read_part(flash, block, off, flash->block_size, part)) > 0) {
    for (int i = 0; i < size; i++) {
      off++;
      if (part[i] != ERASED_BYTE) {
        *end = off;
      }
    }
  }
  return size;
}
