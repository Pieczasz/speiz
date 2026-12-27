/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BYTES_H
#define SPEIZ_BYTES_H

#include <stdint.h>

#define ERASED_BYTE 0xFFu

static inline void put_le32(uint8_t *p, uint32_t value) {
  p[0] = (uint8_t)value;
  p[1] = (uint8_t)(value >> 8);
  p[2] = (uint8_t)(value >> 16);
  p[3] = (uint8_t)(value >> 24);
}

static inline void put_le64(uint8_t *p, uint64_t value) {
  put_le32(p, (uint32_t)value);
  put_le32(p + 4, (uint32_t)(value >> 32));
}

/* A macro, because GCC would not inline a function here, and calls need more code. It uses `p` four
 * times, so never pass it p++. */
#define GET_LE32(p)                                                                                \
  ((uint32_t)(p)[0] | ((uint32_t)(p)[1] << 8) | ((uint32_t)(p)[2] << 16) | ((uint32_t)(p)[3] << 24))

static inline uint64_t get_le64(const uint8_t *p) {
  return (uint64_t)GET_LE32(p) | ((uint64_t)GET_LE32(p + 4) << 32);
}

/* A varint holds 7 bits per byte, the highest first, and only its last byte has a clear top bit.
 * This one is written so that it ends right before `end`. Returns its start. */
uint8_t *speiz_put_varint_before(uint8_t *end, uint64_t number);

/* Returns the start of the next field. */
const uint8_t *speiz_get_varint(const uint8_t *p, uint32_t max_size, uint64_t *number);

#endif
