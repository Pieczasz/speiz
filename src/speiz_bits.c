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

static uint8_t get_byte(speiz_bit_reader_t *reader, int32_t index) {
  const speiz_flash_t *flash = reader->flash;
  uint32_t off = reader->first + (uint32_t)(reader->direction * index);
  uint32_t place = off % sizeof reader->part;
  uint32_t part_off = off - place;

  if (index >= reader->size) {
    return 0;
  }
  if (part_off != reader->part_off) {
    reader->part_off = part_off;
    if (flash->read(flash->ctx, reader->block, part_off, reader->part, sizeof reader->part) != 0) {
      reader->has_failed = true;
    }
  }
  return reader->part[place];
}

uint32_t speiz_get_bits(speiz_bit_reader_t *reader, uint32_t count) {
  uint32_t value = 0;

  for (; count > 0; count--) {
    uint32_t byte = get_byte(reader, reader->bits_used / 8);
    uint32_t bit = (byte >> (7 - reader->bits_used % 8u)) & 1u;
    value = (value << 1) | bit;
    reader->bits_used++;
  }
  return value;
}
