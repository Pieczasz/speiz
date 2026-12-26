/* SPDX-License-Identifier: MIT */
#include "speiz_ring.h"

/* Chunk sizes are rounded with a mask, because a Cortex-M0 has no instruction to divide. */
static bool is_power_of_two(uint32_t number) { return number != 0 && (number & (number - 1)) == 0; }

static bool is_usable(const speiz_flash_t *flash) {
  return flash->block_count >= 2 && is_power_of_two(flash->block_size) &&
         flash->block_size >= SPEIZ_MIN_BLOCK_SIZE && is_power_of_two(flash->prog_size) &&
         flash->prog_size <= SPEIZ_BLOCK_HEADER_SIZE;
}

static speiz_block_state_t read_header(const speiz_flash_t *flash, uint32_t block,
                                       speiz_block_header_t *header) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  if (flash->read(flash->ctx, block, 0, bytes, sizeof bytes) != 0) {
    return SPEIZ_BLOCK_READ_ERROR;
  }
  return speiz_block_header_decode(flash, bytes, header);
}

/* Block 0 comes after SPEIZ_RING_NO_BLOCK. */
static uint32_t block_after(const speiz_flash_t *flash, uint32_t block) {
  return block + 1 < flash->block_count ? block + 1 : 0;
}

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
    speiz_block_state_t state = read_header(flash, block, &header);

    if (state == SPEIZ_BLOCK_READ_ERROR || state == SPEIZ_BLOCK_OTHER_SETTINGS) {
      return -1;
    }
    if (state == SPEIZ_BLOCK_VALID &&
        (ring->newest.block == SPEIZ_RING_NO_BLOCK ||
         speiz_block_seq_newer(header.block_seq, ring->newest.block_header.block_seq))) {
      set_newest(ring, block, &header);
    }
  }
  return 0;
}

/* Data of another format version is kept, so that going back to that firmware still works. */
static int find_block_to_erase(const speiz_ring_t *ring, uint32_t *block) {
  *block = ring->tried_block;
  for (uint32_t i = 0; i < ring->flash->block_count; i++) {
    *block = block_after(ring->flash, *block);
    if (*block == ring->protected_block) {
      continue;
    }

    speiz_block_header_t header;
    speiz_block_state_t state = read_header(ring->flash, *block, &header);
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
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_encode(flash, &header, bytes);

  if (flash->erase(flash->ctx, block) == 0 &&
      flash->prog(flash->ctx, block, 0, bytes, sizeof bytes) == 0) {
    speiz_block_header_t written;
    speiz_block_state_t state = read_header(flash, block, &written);
    if (state == SPEIZ_BLOCK_READ_ERROR) {
      return -1;
    }
    if (state == SPEIZ_BLOCK_VALID && written.block_seq == header.block_seq) {
      set_newest(ring, block, &written);
      return 0;
    }
  }

  /* The block may still hold a valid header, so its number must not be used again. */
  ring->tried_block = block;
  ring->next_seq++;
  return SPEIZ_RING_WRITE_FAILED;
}

/* The numbers decide, not the order on the chip. The protected block is skipped when blocks are
 * erased, and a block that could not be erased keeps its old header. Both can lie between newer
 * blocks. Reading stops at the newest number, so it ends even if the numbers make no sense. */
int speiz_ring_next_block(const speiz_ring_t *ring, speiz_place_t *place) {
  const speiz_flash_t *flash = ring->flash;
  const uint32_t too_far = ring->next_seq - place->block_header.block_seq;
  speiz_place_t next = {.off = SPEIZ_BLOCK_HEADER_SIZE};
  uint32_t closest = too_far;
  uint32_t block = place->block;

  for (uint32_t i = 0; i < flash->block_count && closest > 1; i++) {
    speiz_block_header_t header;
    block = block_after(flash, block);
    speiz_block_state_t state = read_header(flash, block, &header);
    if (state == SPEIZ_BLOCK_READ_ERROR) {
      return -1;
    }
    if (state != SPEIZ_BLOCK_VALID) {
      continue;
    }

    uint32_t distance = header.block_seq - place->block_header.block_seq;
    if (distance != 0 && distance < closest) {
      closest = distance;
      next.block = block;
      next.block_header = header;
    }
  }
  if (closest == too_far) {
    return 0;
  }
  *place = next;
  return 1;
}
