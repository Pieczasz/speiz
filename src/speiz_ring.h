/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_RING_H
#define SPEIZ_RING_H

#include "speiz.h"
#include "speiz_chunk.h"

#define SPEIZ_RING_NO_BLOCK UINT32_MAX
#define SPEIZ_RING_WRITE_FAILED 1

typedef struct speiz_ring {
  speiz_place_t newest; /* the newest block, and where its last valid chunk ends */
  const speiz_flash_t *flash;
  uint32_t protected_block; /* holds the newest data, so it is never erased */
  uint32_t tried_block;     /* the search for the next block to erase starts behind it */
  uint32_t next_seq;
} speiz_ring_t;

/* Returns 0, or -1 if the flash settings are unusable, if the flash was written with other
 * settings, or if it cannot be read. Keeps the pointer to `flash`. All three blocks are
 * SPEIZ_RING_NO_BLOCK while the ring is empty. */
int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash);

/* Starts a new block and drops the oldest one if the ring is full. Returns 0, or
 * SPEIZ_RING_WRITE_FAILED if the block does not work and the next call will try the one after it.
 * Returns -1 if the flash cannot be read or no block may be erased. */
int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t first_time,
                       uint32_t schema_hash);

/* Moves `place` to the start of the block with the next higher number. Returns 1, or 0 if there is
 * none, or -1 if the flash cannot be read. `place` only changes if there is one. */
int speiz_ring_next_block(const speiz_flash_t *flash, speiz_place_t *place);

#endif
