/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BYTES_H
#define SPEIZ_BYTES_H

#include <stdbool.h>
#include <stdint.h>

#define ERASED_BYTE 0xFFu

static inline bool is_erased(const uint8_t *bytes, uint32_t len) {
  for (uint32_t i = 0; i < len; i++) {
    if (bytes[i] != ERASED_BYTE) {
      return false;
    }
  }
  return true;
}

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

static inline uint32_t get_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t get_le64(const uint8_t *p) {
  return (uint64_t)get_le32(p) | ((uint64_t)get_le32(p + 4) << 32);
}

/* A varint has 7 bits of a number in every byte, highest first, and only its last byte has a clear
 * top bit. This one is written backwards, so that it ends right before `end`. Returns its start. */
static inline uint8_t *put_varint_before(uint8_t *end, uint64_t number) {
  *--end = (uint8_t)(number & 0x7F);
  while (number > 0x7F) {
    number >>= 7;
    *--end = (uint8_t)(number | 0x80);
  }
  return end;
}

/* Reads at most `max_size` bytes. Returns the start of the next field. */
static inline const uint8_t *get_varint(const uint8_t *p, uint32_t max_size, uint64_t *number) {
  *number = 0;
  while (max_size > 0) {
    uint8_t byte = *p++;
    *number = (*number << 7) | (byte & 0x7Fu);
    max_size = byte > 0x7F ? max_size - 1 : 0;
  }
  return p;
}

#endif
