/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_RING_H
#define SPEIZ_RING_H

#include "speiz.h"
#include "speiz_block.h"

typedef struct speiz_ring {
  const speiz_flash_t *flash;
  uint32_t used_blocks;
  uint32_t unsupported_blocks;
  uint32_t oldest_block;
  uint32_t oldest_seq;
  uint32_t newest_block;
  uint32_t newest_seq;
  uint32_t newest_boot_id;
} speiz_ring_t;

/* Returns 0, or -1 if the flash settings are unusable or the flash cannot be read. The oldest and
 * newest fields mean nothing while used_blocks is 0. */
int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash);

/* Starts a new block and drops the oldest one if the ring is full. Returns 0 or -1. After an error
 * it is safe to call this again. */
int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t t_base, uint32_t schema_hash);

uint32_t speiz_ring_block_after(const speiz_ring_t *ring, uint32_t block);

int speiz_ring_read_header(const speiz_flash_t *flash, uint32_t block, speiz_block_state_t *state,
                           speiz_block_header_t *header);

#endif
