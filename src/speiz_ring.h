/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_RING_H
#define SPEIZ_RING_H

#include "speiz.h"
#include "speiz_block.h"

typedef struct speiz_ring {
  const speiz_flash_t *flash;
  uint32_t newest_block;
  uint32_t newest_boot_id;
  uint32_t newest_schema_hash;
  uint32_t next_block;
  uint32_t next_seq;
  bool empty;
} speiz_ring_t;

/* Returns 0, or -1 if the flash settings are unusable or the flash cannot be read. The newest
 * fields mean nothing while the ring is empty. */
int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash);

/* The block did not store what was written to it. The next call tries the one after it. */
#define SPEIZ_BLOCK_FAILED 1

/* Starts a new block and drops the oldest one if the ring is full. Returns 0, SPEIZ_BLOCK_FAILED,
 * or -1 if the flash cannot be read or only the newest block is left. That one is never erased, so
 * a broken connection cannot destroy the whole history. */
int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t first_time,
                       uint32_t schema_hash);

uint32_t speiz_ring_block_after(const speiz_ring_t *ring, uint32_t block);

speiz_block_state_t speiz_ring_read_header(const speiz_flash_t *flash, uint32_t block,
                                           speiz_block_header_t *header);

#endif
