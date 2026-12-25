/* SPDX-License-Identifier: MIT */
#include "speiz_ring.h"

#include "speiz_flash.h"

/* Sizes are rounded without a division, because a Cortex-M0 has no instruction for it. */
static bool is_power_of_two(uint32_t number) { return number != 0 && (number & (number - 1)) == 0; }

static bool is_usable(const speiz_flash_t *flash) {
  return flash->block_count >= 2 && flash->block_size > SPEIZ_BLOCK_HEADER_SIZE &&
         is_power_of_two(flash->prog_size) && flash->prog_size <= SPEIZ_BLOCK_HEADER_SIZE;
}

speiz_block_state_t speiz_ring_read_header(const speiz_flash_t *flash, uint32_t block,
                                           speiz_block_header_t *header) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  if (flash->read(flash->ctx, block, 0, bytes, sizeof bytes) != 0) {
    return SPEIZ_BLOCK_READ_ERROR;
  }
  return speiz_block_header_decode(bytes, header);
}

uint32_t speiz_ring_block_after(const speiz_ring_t *ring, uint32_t block) {
  return block + 1 < ring->flash->block_count ? block + 1 : 0;
}

static void set_newest(speiz_ring_t *ring, uint32_t block, const speiz_block_header_t *header) {
  ring->empty = false;
  ring->newest_block = block;
  ring->newest_boot_id = header->boot_id;
  ring->newest_schema_hash = header->schema_hash;
  ring->next_block = speiz_ring_block_after(ring, block);
  ring->next_seq = header->block_seq + 1;
}

int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash) {
  if (!is_usable(flash)) {
    return -1;
  }

  *ring = (speiz_ring_t){.flash = flash, .next_seq = 1, .empty = true};

  for (uint32_t block = 0; block < flash->block_count; block++) {
    speiz_block_header_t header;
    speiz_block_state_t state = speiz_ring_read_header(flash, block, &header);

    if (state == SPEIZ_BLOCK_READ_ERROR) {
      return -1;
    }
    if (state == SPEIZ_BLOCK_VALID &&
        (ring->empty || speiz_block_seq_newer(header.block_seq, ring->next_seq - 1))) {
      set_newest(ring, block, &header);
    }
  }
  return 0;
}

/* Data of another format version is kept, so that going back to that firmware still works. */
static int skip_unsupported_blocks(speiz_ring_t *ring) {
  for (uint32_t i = 0; i < ring->flash->block_count; i++) {
    speiz_block_header_t header;

    if (!ring->empty && ring->next_block == ring->newest_block) {
      return -1;
    }
    speiz_block_state_t state = speiz_ring_read_header(ring->flash, ring->next_block, &header);
    if (state == SPEIZ_BLOCK_READ_ERROR) {
      return -1;
    }
    if (state != SPEIZ_BLOCK_UNSUPPORTED) {
      return 0;
    }
    ring->next_block = speiz_ring_block_after(ring, ring->next_block);
  }
  return -1;
}

int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t first_time,
                       uint32_t schema_hash) {
  if (skip_unsupported_blocks(ring) != 0) {
    return -1;
  }

  const speiz_flash_t *flash = ring->flash;
  uint32_t block = ring->next_block;
  speiz_block_header_t header = {.block_seq = ring->next_seq,
                                 .boot_id = boot_id,
                                 .first_time = first_time,
                                 .schema_hash = schema_hash};
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_encode(&header, bytes);

  int result = SPEIZ_FLASH_WRITE_FAILED;
  if (flash->erase(flash->ctx, block) == 0) {
    result = speiz_flash_write(flash, block, 0, bytes, sizeof bytes);
  }

  if (result == 0) {
    set_newest(ring, block, &header);
  } else if (result == SPEIZ_FLASH_WRITE_FAILED) {
    /* The block may still hold a valid header, so its number must not be used again. */
    ring->next_block = speiz_ring_block_after(ring, block);
    ring->next_seq++;
  }
  return result;
}
