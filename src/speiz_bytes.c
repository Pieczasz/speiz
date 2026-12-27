/* SPDX-License-Identifier: MIT */
#include "speiz_bytes.h"

uint8_t *speiz_put_varint_before(uint8_t *end, uint64_t number) {
  *--end = (uint8_t)(number & 0x7F);
  while (number > 0x7F) {
    number >>= 7;
    *--end = (uint8_t)(number | 0x80);
  }
  return end;
}

const uint8_t *speiz_get_varint(const uint8_t *p, uint32_t max_size, uint64_t *number) {
  *number = 0;
  for (uint32_t i = 0; i < max_size; i++) {
    uint8_t byte = *p++;
    *number = (*number << 7) | (byte & 0x7Fu);
    if (byte <= 0x7F) {
      break;
    }
  }
  return p;
}
