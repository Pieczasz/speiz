/* SPDX-License-Identifier: MIT */
#include "speiz_ring.h"

#include "speiz_flash.h"

static bool is_usable(const speiz_flash_t *flash) {
  return flash->block_count >= 2 && flash->block_size > SPEIZ_BLOCK_HEADER_SIZE &&
         flash->prog_size != 0 && SPEIZ_BLOCK_HEADER_SIZE % flash->prog_size == 0;
}

int speiz_ring_read_header(const speiz_flash_t *flash, uint32_t block, speiz_block_state_t *state,
                           speiz_block_header_t *header) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  if (flash->read(flash->ctx, block, 0, bytes, sizeof bytes) != 0)
    return -1;
  *state = speiz_block_header_decode(bytes, header);
  return 0;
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

static int find_oldest_from(speiz_ring_t *ring, uint32_t block) {
  while (block != ring->newest_block) {
    speiz_block_state_t state;
    speiz_block_header_t header;

    if (speiz_ring_read_header(ring->flash, block, &state, &header) != 0)
      return -1;
    if (state == SPEIZ_BLOCK_VALID)
      break;
    block = speiz_ring_block_after(ring, block);
  }
  ring->oldest_block = block;
  return 0;
}

int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash) {
  if (!is_usable(flash))
    return -1;

  *ring = (speiz_ring_t){.flash = flash, .next_seq = 1, .empty = true};

  for (uint32_t block = 0; block < flash->block_count; block++) {
    speiz_block_state_t state;
    speiz_block_header_t header;

    if (speiz_ring_read_header(flash, block, &state, &header) != 0)
      return -1;
    if (state == SPEIZ_BLOCK_UNSUPPORTED)
      ring->unsupported_blocks++;
    if (state == SPEIZ_BLOCK_VALID &&
        (ring->empty || speiz_block_seq_newer(header.block_seq, ring->next_seq - 1)))
      set_newest(ring, block, &header);
  }
  return ring->empty ? 0 : find_oldest_from(ring, ring->next_block);
}

int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t t_base,
                       uint32_t schema_hash) {
  const speiz_flash_t *flash = ring->flash;
  uint32_t block = ring->next_block;
  uint32_t block_after = speiz_ring_block_after(ring, block);
  speiz_block_state_t state;
  speiz_block_header_t header;
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  if (speiz_ring_read_header(flash, block, &state, &header) != 0)
    return -1;
  if (state == SPEIZ_BLOCK_UNSUPPORTED) {
    ring->next_block = block_after;
    return 1;
  }
  if (!ring->empty && block == ring->oldest_block && find_oldest_from(ring, block_after) != 0)
    return -1;

  header = (speiz_block_header_t){.block_seq = ring->next_seq,
                                  .boot_id = boot_id,
                                  .t_base = t_base,
                                  .schema_hash = schema_hash};
  speiz_block_header_encode(&header, bytes);

  /* A failed block may still hold a valid header, so its number must not be used again. */
  ring->next_block = block_after;
  ring->next_seq++;
  if (flash->erase(flash->ctx, block) != 0 ||
      speiz_flash_write(flash, block, 0, bytes, sizeof bytes) != 0)
    return 1;

  if (ring->empty)
    ring->oldest_block = block;
  set_newest(ring, block, &header);
  return 0;
}
