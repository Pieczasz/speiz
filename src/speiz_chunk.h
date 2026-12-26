/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_CHUNK_H
#define SPEIZ_CHUNK_H

#include "speiz.h"
#include "speiz_block.h"

#include <stdbool.h>

#define SPEIZ_CHUNK_MAX_HEADER_SIZE 18u
#define SPEIZ_CHUNK_MAX_RESTARTS 127u
#define SPEIZ_CHUNK_MAX_SERIES 127u

/* Where a chunk is, and the header of the block around it. */
typedef struct speiz_place {
  speiz_block_header_t block_header;
  uint32_t block;
  uint32_t off;
} speiz_place_t;

typedef struct speiz_chunk_header {
  uint64_t first_time;
  uint32_t boot_id; /* at most SPEIZ_CHUNK_MAX_RESTARTS more than the one of the block */
  uint16_t payload_size;
  uint8_t series;       /* at most SPEIZ_CHUNK_MAX_SERIES */
  bool second_try;      /* the first try may have left a readable copy */
  uint32_t payload_crc; /* set by speiz_chunk_find, like payload_off */
  uint32_t payload_off;
} speiz_chunk_header_t;

/* Rounds up to whole program units. */
uint32_t speiz_chunk_size_on_flash(const speiz_flash_t *flash, uint32_t size);

bool speiz_chunk_fits(const speiz_flash_t *flash, uint32_t header_size, uint32_t payload_size,
                      uint32_t space);

/* Writes the header right in front of `payload`, where SPEIZ_CHUNK_MAX_HEADER_SIZE bytes are free.
 * Returns where it starts. */
uint8_t *speiz_chunk_seal(uint8_t *payload, const speiz_chunk_header_t *header,
                          const speiz_block_header_t *block_header);

/* Moves `place` behind the next valid chunk. Returns 1, 0 if there is none and `place` is where the
 * erased rest begins, or -1 if the flash cannot be read. */
int speiz_chunk_find(const speiz_flash_t *flash, speiz_place_t *place,
                     speiz_chunk_header_t *header);

#endif
