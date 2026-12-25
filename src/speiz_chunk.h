/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_CHUNK_H
#define SPEIZ_CHUNK_H

#include "speiz.h"

#include <stdbool.h>

#define SPEIZ_CHUNK_HEADER_SIZE 16u
#define SPEIZ_CHUNK_MAX_TIME UINT64_C(0x00FFFFFFFFFFFFFF)
#define SPEIZ_CHUNK_MAX_RESTARTS 127u

typedef struct speiz_chunk_header {
  uint64_t first_time;
  uint32_t content_crc; /* leaves out the last two fields, filled in by speiz_chunk_check */
  uint16_t payload_size;
  uint8_t series;
  uint8_t codec;
  uint8_t restarts; /* since the block was started */
  bool second_try;  /* the first try may have left a readable copy */
} speiz_chunk_header_t;

typedef enum speiz_chunk_state {
  SPEIZ_CHUNK_VALID,
  SPEIZ_CHUNK_NONE,
  SPEIZ_CHUNK_CORRUPT,
} speiz_chunk_state_t;

/* Fills in the first SPEIZ_CHUNK_HEADER_SIZE bytes of `chunk`. The payload must already follow. */
void speiz_chunk_seal(uint8_t *chunk, const speiz_chunk_header_t *header);

/* Bytes the chunk takes on flash, padding included. */
uint32_t speiz_chunk_size_on_flash(const speiz_flash_t *flash, uint16_t payload_size);

/* A payload size of 0 or 0xFFFF never fits, because that is how zeroed and erased flash look. */
bool speiz_chunk_fits(const speiz_flash_t *flash, uint16_t payload_size, uint32_t space);

/* Checks the chunk at `off`, payload included. CORRUPT has a payload_size that fits in the
 * block, so the chunk can be skipped. If the size itself is damaged, the later chunks in the block
 * are lost too. Returns 0, or -1 if the flash cannot be read. */
int speiz_chunk_check(const speiz_flash_t *flash, uint32_t block, uint32_t off,
                      speiz_chunk_state_t *state, speiz_chunk_header_t *header);

#endif
