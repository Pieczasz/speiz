/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_CHUNK_H
#define SPEIZ_CHUNK_H

#include "speiz.h"
#include "speiz_block.h"

#include <stdbool.h>

#define SPEIZ_CHUNK_MAX_HEADER_SIZE 19u /* 4 + 1 + 1 + 1 + 2 + 10, see docs/format.md */
#define SPEIZ_CHUNK_MAX_SAMPLES 256u
#define SPEIZ_CHUNK_MAX_RESTARTS 127u
#define SPEIZ_CHUNK_MAX_SERIES 127u /* reserved for speiz itself, applications use 0 to 126 */

typedef struct speiz_chunk_header {
  uint64_t first_time;
  uint32_t boot_id;      /* at most SPEIZ_CHUNK_MAX_RESTARTS more than the one of the block */
  uint16_t samples;      /* 1 to SPEIZ_CHUNK_MAX_SAMPLES */
  uint16_t payload_size; /* at least 1, and it must fit in a block */
  uint8_t series;        /* at most SPEIZ_CHUNK_MAX_SERIES */
  bool second_try;       /* the first try may have left a readable copy */
  /* speiz_chunk_find and speiz_chunk_write set the rest. */
  uint32_t payload_crc;
  uint32_t off; /* where the chunk starts in its block */
  uint32_t payload_off;
} speiz_chunk_header_t;

bool speiz_chunk_fits(const speiz_flash_t *flash, uint32_t payload_off, uint32_t payload_size);

/* Writes a chunk at `off` in the block of `place`. Returns false if there is no room. Only
 * speiz_chunk_find shows whether writing worked. */
bool speiz_chunk_write(const speiz_flash_t *flash, const speiz_place_t *place, uint32_t off,
                       speiz_chunk_header_t *header, const uint8_t *payload);

/* Moves `place` behind the next valid chunk. Returns 1, 0 if there is none and `place` is where the
 * erased rest begins, or an error. */
int speiz_chunk_find(const speiz_flash_t *flash, speiz_place_t *place,
                     speiz_chunk_header_t *header);

#endif
