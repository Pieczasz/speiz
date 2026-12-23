/* SPDX-License-Identifier: MIT */
#include "speiz_ring.h"

#include <string.h>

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

static void add_block(speiz_ring_t *ring, uint32_t block, const speiz_block_header_t *header) {
  bool first = ring->used_blocks == 0;

  if (first || speiz_block_seq_newer(header->block_seq, ring->newest_seq)) {
    ring->newest_block = block;
    ring->newest_seq = header->block_seq;
    ring->newest_boot_id = header->boot_id;
  }
  if (first || speiz_block_seq_newer(ring->oldest_seq, header->block_seq)) {
    ring->oldest_block = block;
    ring->oldest_seq = header->block_seq;
  }
  ring->used_blocks++;
}

static int forget_oldest_block(speiz_ring_t *ring) {
  uint32_t block = speiz_ring_block_after(ring, ring->oldest_block);
  uint32_t seq = ring->newest_seq;

  while (block != ring->newest_block) {
    speiz_block_state_t state;
    speiz_block_header_t header;

    if (speiz_ring_read_header(ring->flash, block, &state, &header) != 0)
      return -1;
    if (state == SPEIZ_BLOCK_VALID) {
      seq = header.block_seq;
      break;
    }
    block = speiz_ring_block_after(ring, block);
  }
  ring->oldest_block = block;
  ring->oldest_seq = seq;
  ring->used_blocks--;
  return 0;
}

int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash) {
  if (!is_usable(flash))
    return -1;

  memset(ring, 0, sizeof *ring);
  ring->flash = flash;

  for (uint32_t block = 0; block < flash->block_count; block++) {
    speiz_block_state_t state;
    speiz_block_header_t header;

    if (speiz_ring_read_header(flash, block, &state, &header) != 0)
      return -1;
    if (state == SPEIZ_BLOCK_VALID)
      add_block(ring, block, &header);
    else if (state == SPEIZ_BLOCK_UNSUPPORTED)
      ring->unsupported_blocks++;
  }
  return 0;
}

int speiz_ring_advance(speiz_ring_t *ring, uint32_t boot_id, uint64_t t_base,
                       uint32_t schema_hash) {
  const speiz_flash_t *flash = ring->flash;
  bool empty = ring->used_blocks == 0;
  uint32_t block = empty ? 0 : speiz_ring_block_after(ring, ring->newest_block);
  speiz_block_state_t state;
  speiz_block_header_t header;
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  if (speiz_ring_read_header(flash, block, &state, &header) != 0 ||
      state == SPEIZ_BLOCK_UNSUPPORTED)
    return -1;
  if (!empty && block == ring->oldest_block && forget_oldest_block(ring) != 0)
    return -1;
  if (flash->erase(flash->ctx, block) != 0)
    return -1;

  header = (speiz_block_header_t){.block_seq = ring->newest_seq + 1,
                                  .boot_id = boot_id,
                                  .t_base = t_base,
                                  .schema_hash = schema_hash};
  speiz_block_header_encode(&header, bytes);
  if (flash->prog(flash->ctx, block, 0, bytes, sizeof bytes) != 0)
    return -1;

  add_block(ring, block, &header);
  return 0;
}
