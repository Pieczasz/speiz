/* SPDX-License-Identifier: MIT */
#include "speiz_ring.h"

/* The numbers wrap around, so newer means less than half the number range ahead. */
#define HALF_RANGE 0x7FFFFFFFu

static bool is_power_of_two(uint32_t number) { return number != 0 && (number & (number - 1)) == 0; }

static bool is_usable(const speiz_flash_t *flash) {
  return flash->block_count >= 2 && is_power_of_two(flash->block_size) &&
         flash->block_size >= SPEIZ_MIN_BLOCK_SIZE && is_power_of_two(flash->prog_size) &&
         flash->prog_size <= SPEIZ_BLOCK_HEADER_SIZE;
}

static uint32_t block_after(const speiz_flash_t *flash, uint32_t block) {
  return block + 1 < flash->block_count ? block + 1 : 0;
}

static uint32_t numbers_between(uint32_t older, uint32_t newer) { return newer - older - 1; }

static void set_newest(speiz_ring_t *ring, uint32_t block, const speiz_block_header_t *header) {
  ring->newest.block_header = *header;
  ring->newest.block = block;
  ring->newest.off = SPEIZ_BLOCK_HEADER_SIZE;
  ring->tried_block = block;
  ring->next_seq = header->block_seq + 1;
}

int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash) {
  if (!is_usable(flash)) {
    return -1;
  }

  *ring = (speiz_ring_t){.newest = {.block = SPEIZ_RING_NO_BLOCK, .off = flash->block_size},
                         .flash = flash,
                         .protected_block = SPEIZ_RING_NO_BLOCK,
                         .tried_block = SPEIZ_RING_NO_BLOCK,
                         .next_seq = 1};

  for (uint32_t block = 0; block < flash->block_count; block++) {
    speiz_block_header_t header;
    speiz_block_state_t state = speiz_block_header_read(flash, block, &header);

    if (state == SPEIZ_BLOCK_READ_ERROR || state == SPEIZ_BLOCK_OTHER_SETTINGS) {
      return -1;
    }
    if (state == SPEIZ_BLOCK_VALID &&
        (ring->newest.block == SPEIZ_RING_NO_BLOCK ||
         numbers_between(ring->newest.block_header.block_seq, header.block_seq) < HALF_RANGE)) {
      set_newest(ring, block, &header);
    }
  }
  return 0;
}

/* Blocks of another format version are kept, so that going back to that firmware still works. */
static int find_block_to_erase(const speiz_ring_t *ring, uint32_t *block) {
  *block = ring->tried_block;
  for (uint32_t i = 0; i < ring->flash->block_count; i++) {
    *block = block_after(ring->flash, *block);
    if (*block == ring->protected_block) {
      continue;
    }

    speiz_block_header_t header;
    speiz_block_state_t state = speiz_block_header_read(ring->flash, *block, &header);
    if (state == SPEIZ_BLOCK_READ_ERROR) {
      return -1;
    }
    if (state == SPEIZ_BLOCK_VALID || state == SPEIZ_BLOCK_NONE) {
      return 0;
    }
  }
  return -1;
}

int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t first_time,
                       uint32_t schema_hash) {
  uint32_t block;
  if (find_block_to_erase(ring, &block) != 0) {
    return -1;
  }

  const speiz_flash_t *flash = ring->flash;
  speiz_block_header_t header = {.block_seq = ring->next_seq,
                                 .boot_id = boot_id,
                                 .first_time = first_time,
                                 .schema_hash = schema_hash};

  if (flash->erase(flash->ctx, block) == 0 &&
      speiz_block_header_write(flash, block, &header) == 0) {
    speiz_block_state_t state = speiz_block_header_read(flash, block, &header);
    if (state == SPEIZ_BLOCK_READ_ERROR) {
      return -1;
    }
    if (state == SPEIZ_BLOCK_VALID && header.block_seq == ring->next_seq) {
      set_newest(ring, block, &header);
      return 0;
    }
  }

  /* The block may still hold a valid header with this number. */
  ring->tried_block = block;
  ring->next_seq++;
  return SPEIZ_RING_WRITE_FAILED;
}

/* Newer blocks are not always next to each other, because some blocks are skipped. */
int speiz_ring_next_block(const speiz_ring_t *ring, speiz_place_t *place) {
  const speiz_flash_t *flash = ring->flash;
  uint32_t smallest_gap = numbers_between(place->block_header.block_seq, ring->next_seq);
  uint32_t block = place->block;
  uint32_t next = SPEIZ_RING_NO_BLOCK;

  for (uint32_t i = 0; i < flash->block_count && smallest_gap > 0; i++) {
    speiz_block_header_t header;
    block = block_after(flash, block);
    speiz_block_state_t state = speiz_block_header_read(flash, block, &header);
    if (state == SPEIZ_BLOCK_READ_ERROR) {
      return -1;
    }
    if (state != SPEIZ_BLOCK_VALID) {
      continue;
    }

    uint32_t gap = numbers_between(place->block_header.block_seq, header.block_seq);
    if (gap < smallest_gap) {
      smallest_gap = gap;
      next = block;
    }
  }
  if (next == SPEIZ_RING_NO_BLOCK) {
    return 0;
  }
  if (speiz_block_header_read(flash, next, &place->block_header) != SPEIZ_BLOCK_VALID) {
    return -1;
  }
  place->block = next;
  place->off = SPEIZ_BLOCK_HEADER_SIZE;
  return 1;
}
