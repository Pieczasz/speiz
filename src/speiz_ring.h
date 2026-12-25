/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_RING_H
#define SPEIZ_RING_H

#include "speiz.h"
#include "speiz_chunk.h"

#define SPEIZ_RING_WRITE_FAILED 1

typedef struct speiz_ring {
  const speiz_flash_t *flash;
  speiz_place_t newest; /* the newest block, and where its last valid chunk ends */
  uint32_t next_block;
  uint32_t next_seq;
  bool empty;
} speiz_ring_t;

/* Returns 0, or -1 if the flash settings are unusable or the flash cannot be read. Keeps the
 * pointer to `flash`. `newest` is all 0 while the ring is empty. */
int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash);

/* Starts a new block and drops the oldest one if the ring is full. Returns 0, or
 * SPEIZ_RING_WRITE_FAILED if the block does not work and the next call will try the one after it.
 * Returns -1 if the flash cannot be read or only the newest block is left, which is never erased.
 */
int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t first_time,
                       uint32_t schema_hash);

uint32_t speiz_ring_block_after(const speiz_ring_t *ring, uint32_t block);

speiz_block_state_t speiz_ring_read_header(const speiz_flash_t *flash, uint32_t block,
                                           speiz_block_header_t *header);

#endif
