/* SPDX-License-Identifier: MIT */
#include "speiz_bits.h"

void speiz_put_bits(speiz_bit_writer_t *writer, uint32_t value, uint32_t count) {
  while (count > 0) {
    count--;
    int32_t index = writer->bits_used / 8;
    uint8_t *byte = &writer->first[writer->direction * index];
    uint32_t bit_in_byte = writer->bits_used % 8u;
    if (bit_in_byte == 0) {
      *byte = 0;
    }
    uint32_t bit = (value >> count) & 1u;
    *byte |= (uint8_t)(bit << (7 - bit_in_byte));
    writer->bits_used++;
  }
}

uint32_t speiz_get_bits(speiz_bit_reader_t *reader, uint32_t count) {
  uint32_t value = 0;

  for (; count > 0; count--) {
    value <<= 1;
    int32_t index = reader->bits_used / 8;
    if (index < reader->size) {
      uint32_t byte = reader->first[reader->direction * index];
      value |= (byte >> (7 - reader->bits_used % 8u)) & 1u;
    }
    reader->bits_used++;
  }
  return value;
}
