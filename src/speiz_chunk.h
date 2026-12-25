/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_CHUNK_H
#define SPEIZ_CHUNK_H

#include "speiz.h"
#include "speiz_block.h"

#include <stdbool.h>

#define SPEIZ_CHUNK_MAX_HEADER_SIZE 18u
#define SPEIZ_CHUNK_MAX_RESTARTS 127u

/* Where a chunk is. Its time and its checksum depend on the header of the block. */
typedef struct speiz_place {
  speiz_block_header_t block_header;
  uint32_t block;
  uint32_t off;
} speiz_place_t;

typedef struct speiz_chunk_header {
  uint64_t first_time;
  uint16_t payload_size;
  uint8_t series;
  uint8_t restarts;     /* since the block was started */
  bool second_try;      /* the first try may have left a readable copy */
  uint32_t payload_crc; /* this and the next field are filled in by speiz_chunk_check */
  uint32_t payload_off;
} speiz_chunk_header_t;

typedef enum speiz_chunk_state {
  SPEIZ_CHUNK_VALID,
  SPEIZ_CHUNK_NONE,
  SPEIZ_CHUNK_CORRUPT,
  SPEIZ_CHUNK_READ_ERROR,
} speiz_chunk_state_t;

/* Rounds up to whole program units. */
uint32_t speiz_chunk_size_on_flash(const speiz_flash_t *flash, uint32_t size);

/* A payload size of 0 or 0x3FFF never fits, because that is how zeroed and erased flash look. */
bool speiz_chunk_fits(const speiz_flash_t *flash, uint32_t header_size, uint32_t payload_size,
                      uint32_t space);

/* `chunk` holds SPEIZ_CHUNK_MAX_HEADER_SIZE free bytes and then the payload. The size of the header
 * varies, so it is written right in front of the payload. Returns where it starts. */
uint8_t *speiz_chunk_seal(uint8_t *chunk, const speiz_chunk_header_t *header,
                          const speiz_block_header_t *block_header);

/* Checks the chunk at `place`, payload included. CORRUPT has a payload_size that fits in the
 * block, so the chunk can be skipped. If the size itself is damaged, the later chunks in the block
 * are lost too. */
speiz_chunk_state_t speiz_chunk_check(const speiz_flash_t *flash, const speiz_place_t *place,
                                      speiz_chunk_header_t *header);

#endif
