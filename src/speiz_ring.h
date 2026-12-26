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
  uint32_t protected_block; /* holds the newest data, never erased */
  uint32_t tried_block;     /* the next block to erase comes after it */
  uint32_t next_seq;
} speiz_ring_t;

/* Finds the newest block. Returns 0, or -1 if the settings or the format version are wrong or
 * reading fails. */
int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash);

/* Starts a new block, in place of the oldest one if the ring is full. Returns 0,
 * SPEIZ_RING_WRITE_FAILED if the next call will try another block, or -1. */
int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t first_time,
                       uint32_t schema_hash);

/* Moves `place` to the next newer block. Returns 1, 0 if there is none, or -1. */
int speiz_ring_next_block(const speiz_ring_t *ring, speiz_place_t *place);

#endif
