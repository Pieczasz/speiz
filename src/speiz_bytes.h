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

static inline void put_le16(uint8_t *p, uint16_t value) {
  p[0] = (uint8_t)value;
  p[1] = (uint8_t)(value >> 8);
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

static inline uint16_t get_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static inline uint32_t get_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t get_le64(const uint8_t *p) {
  return (uint64_t)get_le32(p) | ((uint64_t)get_le32(p + 4) << 32);
}

#endif
