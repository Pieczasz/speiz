/* SPDX-License-Identifier: MIT */
#include "speiz_crc32c.h"

/* Reflected Castagnoli polynomial 0x82F63B78, 4 bits per step: 64 B of table instead of 1 KB. */
static const uint32_t crc32c_table[16] = {
    0x00000000UL, 0x105EC76FUL, 0x20BD8EDEUL, 0x30E349B1UL, 0x417B1DBCUL, 0x5125DAD3UL,
    0x61C69362UL, 0x7198540DUL, 0x82F63B78UL, 0x92A8FC17UL, 0xA24BB5A6UL, 0xB21572C9UL,
    0xC38D26C4UL, 0xD3D3E1ABUL, 0xE330A81AUL, 0xF36E6F75UL,
};

uint32_t speiz_crc32c(uint32_t crc, const void *data, size_t len) {
  const uint8_t *bytes = data;
  crc = ~crc;
  while (len--) {
    crc ^= *bytes++;
    crc = (crc >> 4) ^ crc32c_table[crc & 0xFu];
    crc = (crc >> 4) ^ crc32c_table[crc & 0xFu];
  }
  return ~crc;
}
