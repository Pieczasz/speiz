/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

#include <string.h>

int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash) {
  if (speiz_ring_scan(&log->ring, flash) != 0)
    return -1;
  log->boot_id = log->ring.newest_boot_id + 1;
  log->schema_hash = schema_hash;
  log->write_off = flash->block_size;
  return 0;
}

int speiz_log_append(speiz_log_t *log, const speiz_chunk_header_t *header, uint8_t *chunk) {
  const speiz_flash_t *flash = log->ring.flash;
  uint32_t used = SPEIZ_CHUNK_HEADER_SIZE + header->payload_size;
  uint32_t size = speiz_chunk_size_on_flash(flash, header->payload_size);

  if (header->payload_size == 0 || header->payload_size == 0xFFFF ||
      size > flash->block_size - SPEIZ_BLOCK_HEADER_SIZE)
    return -1;

  if (size > flash->block_size - log->write_off) {
    log->write_off = flash->block_size;
    if (speiz_ring_advance(&log->ring, log->boot_id, header->t_start, log->schema_hash) != 0)
      return -1;
    log->write_off = SPEIZ_BLOCK_HEADER_SIZE;
  }

  speiz_chunk_seal(chunk, header);
  memset(chunk + used, 0xFF, size - used);
  if (flash->prog(flash->ctx, log->ring.newest_block, log->write_off, chunk, size) != 0) {
    log->write_off = flash->block_size;
    return -1;
  }
  log->write_off += size;
  return 0;
}

speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log) {
  return (speiz_log_cursor_t){.block = log->ring.oldest_block};
}

static int enter_block(const speiz_log_t *log, speiz_log_cursor_t *cursor) {
  const speiz_flash_t *flash = log->ring.flash;
  speiz_block_state_t state;
  speiz_block_header_t header;

  if (speiz_ring_read_header(flash, cursor->block, &state, &header) != 0)
    return -1;
  if (state == SPEIZ_BLOCK_VALID) {
    cursor->boot_id = header.boot_id;
    cursor->off = SPEIZ_BLOCK_HEADER_SIZE;
  } else {
    cursor->off = flash->block_size;
  }
  return 0;
}

int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor, speiz_log_entry_t *entry) {
  const speiz_flash_t *flash = log->ring.flash;

  if (log->ring.used_blocks == 0)
    return 0;

  for (;;) {
    speiz_chunk_state_t state;

    if (cursor->off == 0 && enter_block(log, cursor) != 0)
      return -1;
    if (speiz_chunk_check(flash, cursor->block, cursor->off, &state, &entry->header) != 0)
      return -1;

    if (state == SPEIZ_CHUNK_NONE) {
      if (cursor->block == log->ring.newest_block)
        return 0;
      cursor->block = speiz_ring_block_after(&log->ring, cursor->block);
      cursor->off = 0;
      continue;
    }

    uint32_t chunk_off = cursor->off;
    cursor->off += speiz_chunk_size_on_flash(flash, entry->header.payload_size);
    if (state == SPEIZ_CHUNK_VALID) {
      entry->boot_id = cursor->boot_id;
      entry->block = cursor->block;
      entry->payload_off = chunk_off + SPEIZ_CHUNK_HEADER_SIZE;
      return 1;
    }
  }
}
