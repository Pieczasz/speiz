/* SPDX-License-Identifier: MIT */
#include "speiz_flash.h"

#include <string.h>

#define COMPARE_BUFFER_SIZE 32u

int speiz_flash_write(const speiz_flash_t *flash, uint32_t block, uint32_t off, const uint8_t *data,
                      uint32_t len) {
  uint8_t stored[COMPARE_BUFFER_SIZE];

  if (flash->prog(flash->ctx, block, off, data, len) != 0)
    return -1;

  while (len > 0) {
    uint32_t part = len < sizeof stored ? len : sizeof stored;
    if (flash->read(flash->ctx, block, off, stored, part) != 0 || memcmp(stored, data, part) != 0)
      return -1;
    off += part;
    data += part;
    len -= part;
  }
  return 0;
}
