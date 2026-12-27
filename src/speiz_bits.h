/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BITS_H
#define SPEIZ_BITS_H

#include "speiz.h"

#include <stdbool.h>

#define SPEIZ_FORWARDS 1
#define SPEIZ_BACKWARDS (-1)

typedef struct speiz_bit_writer {
  uint8_t *first;
  uint16_t bits_used;
  int16_t direction;
} speiz_bit_writer_t;

/* Reads from flash in small parts, so nobody needs a buffer for a whole payload. */
typedef struct speiz_bit_reader {
  const speiz_flash_t *flash;
  uint32_t block;
  uint32_t first; /* offset in the block */
  uint16_t size;
  uint16_t bits_used;
  int16_t direction;
  bool has_failed; /* the flash could not be read */
  uint8_t part[8];
  uint32_t part_off; /* where `part` was read, 0 if nothing was read yet */
} speiz_bit_reader_t;

/* Writes the lowest `count` bits of `value`, highest bit first. */
void speiz_put_bits(speiz_bit_writer_t *writer, uint32_t value, uint32_t count);

/* Bits after the end read as 0 and still count as used. */
uint32_t speiz_get_bits(speiz_bit_reader_t *reader, uint32_t count);

#endif
