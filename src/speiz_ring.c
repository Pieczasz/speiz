/* SPDX-License-Identifier: MIT */
#include "speiz_ring.h"

#include "speiz_block.h"

#include <string.h>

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

int speiz_ring_scan(speiz_ring_t *ring, const speiz_flash_t *flash) {
  memset(ring, 0, sizeof *ring);
  ring->flash = flash;

  for (uint32_t block = 0; block < flash->block_count; block++) {
    uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
    speiz_block_header_t header;

    if (flash->read(flash->ctx, block, 0, bytes, sizeof bytes) != 0)
      return -1;

    speiz_block_state_t state = speiz_block_header_decode(bytes, &header);
    if (state == SPEIZ_BLOCK_VALID)
      add_block(ring, block, &header);
    else if (state == SPEIZ_BLOCK_UNSUPPORTED)
      ring->unsupported_blocks++;
  }
  return 0;
}
