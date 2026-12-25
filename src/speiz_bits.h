/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BITS_H
#define SPEIZ_BITS_H

#include <stdint.h>

#define SPEIZ_FORWARDS 1
#define SPEIZ_BACKWARDS (-1)

/* `direction` tells which byte follows `first`: the next one or the one before it. */
typedef struct speiz_bit_writer {
  uint8_t *first;
  uint16_t bits_used;
  int16_t direction;
} speiz_bit_writer_t;

typedef struct speiz_bit_reader {
  const uint8_t *first;
  uint16_t size;
  uint16_t bits_used;
  int16_t direction;
} speiz_bit_reader_t;

/* Writes the lowest `count` bits of `value`, highest bit first. The caller makes sure they fit. */
void speiz_put_bits(speiz_bit_writer_t *writer, uint32_t value, uint32_t count);

/* Bits after the end read as 0 and still count as used, so the caller can notice them. */
uint32_t speiz_get_bits(speiz_bit_reader_t *reader, uint32_t count);

#endif
