/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

#include "speiz_bytes.h"
#include "speiz_flash.h"

#include <string.h>

static int resume(speiz_log_t *log) {
  const speiz_flash_t *flash = log->ring.flash;
  uint32_t off = SPEIZ_BLOCK_HEADER_SIZE;
  uint8_t restarts = 0;
  bool intact = true;

  for (;;) {
    speiz_chunk_header_t header;
    speiz_chunk_state_t state = speiz_chunk_check(flash, log->ring.newest_block, off, &header);

    if (state == SPEIZ_CHUNK_READ_ERROR) {
      return -1;
    }
    if (state == SPEIZ_CHUNK_NONE) {
      break;
    }
    if (state == SPEIZ_CHUNK_VALID) {
      restarts = header.restarts;
    } else {
      intact = false;
    }
    off += speiz_chunk_size_on_flash(flash, header.payload_size);
  }

  log->boot_id += restarts;
  if (!intact || restarts == SPEIZ_CHUNK_MAX_RESTARTS ||
      log->ring.newest_schema_hash != log->schema_hash) {
    return 0;
  }

  int erased = speiz_flash_is_erased(flash, log->ring.newest_block, off);
  if (erased == -1) {
    return -1;
  }
  if (erased == 1) {
    log->write_off = off;
  }
  return 0;
}

int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash) {
  if (speiz_ring_scan(&log->ring, flash) != 0) {
    return -1;
  }
  log->boot_id = log->ring.newest_boot_id + 1;
  log->schema_hash = schema_hash;
  log->write_off = flash->block_size;
  log->failed_blocks = 0;
  log->write_failed = false;
  return log->ring.empty ? 0 : resume(log);
}

static int start_block(speiz_log_t *log, uint64_t first_time) {
  int result = speiz_ring_advance(&log->ring, log->boot_id, first_time, log->schema_hash);
  log->write_off = result == 0 ? SPEIZ_BLOCK_HEADER_SIZE : log->ring.flash->block_size;
  return result;
}

static int write_chunk(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk,
                       uint32_t size) {
  const speiz_ring_t *ring = &log->ring;

  header->restarts = (uint8_t)(log->boot_id - ring->newest_boot_id);
  header->second_try = log->write_failed;
  speiz_chunk_seal(chunk, header);
  if (speiz_flash_write(ring->flash, ring->newest_block, log->write_off, chunk, size) != 0) {
    log->write_failed = true;
    return SPEIZ_FLASH_WRITE_FAILED;
  }
  log->write_off += size;
  log->failed_blocks = 0;
  log->write_failed = false;
  return 0;
}

int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk) {
  const speiz_flash_t *flash = log->ring.flash;

  if (header->first_time > SPEIZ_CHUNK_MAX_TIME ||
      !speiz_chunk_fits(flash, header->payload_size, flash->block_size - SPEIZ_BLOCK_HEADER_SIZE)) {
    return -1;
  }

  uint32_t used = SPEIZ_CHUNK_HEADER_SIZE + header->payload_size;
  uint32_t size = speiz_chunk_size_on_flash(flash, header->payload_size);
  memset(chunk + used, ERASED_BYTE, size - used);

  while (log->failed_blocks < SPEIZ_LOG_MAX_FAILED_BLOCKS) {
    int result = 0;
    if (size > flash->block_size - log->write_off) {
      result = start_block(log, header->first_time);
    }
    if (result == 0) {
      result = write_chunk(log, header, chunk, size);
    }
    if (result != SPEIZ_FLASH_WRITE_FAILED) {
      return result;
    }

    log->write_off = flash->block_size;
    log->failed_blocks++;
  }
  return -1;
}

speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log) {
  /* Half the number range back, so that every block of the ring counts as newer. */
  return (speiz_log_cursor_t){.block = log->ring.next_block,
                              .block_seq = log->ring.next_seq - 0x80000000u};
}

static int enter_block(const speiz_log_t *log, speiz_log_cursor_t *cursor) {
  const speiz_flash_t *flash = log->ring.flash;
  speiz_block_header_t header;
  speiz_block_state_t state = speiz_ring_read_header(flash, cursor->block, &header);

  if (state == SPEIZ_BLOCK_READ_ERROR) {
    return -1;
  }
  /* A block that could not be erased keeps its old header, long after its neighbours moved on. */
  if (state == SPEIZ_BLOCK_VALID && speiz_block_seq_newer(header.block_seq, cursor->block_seq)) {
    cursor->block_seq = header.block_seq;
    cursor->boot_id = header.boot_id;
    cursor->off = SPEIZ_BLOCK_HEADER_SIZE;
  } else {
    cursor->off = flash->block_size;
  }
  return 0;
}

static bool is_second_copy(const speiz_log_cursor_t *cursor, const speiz_log_entry_t *entry) {
  return entry->header.second_try && entry->header.content_crc == cursor->last_crc &&
         entry->boot_id == cursor->last_boot_id;
}

int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor, speiz_log_entry_t *entry) {
  const speiz_flash_t *flash = log->ring.flash;

  if (log->ring.empty) {
    return 0;
  }

  for (;;) {
    if (cursor->off == 0 && enter_block(log, cursor) != 0) {
      return -1;
    }
    speiz_chunk_state_t state =
        speiz_chunk_check(flash, cursor->block, cursor->off, &entry->header);
    if (state == SPEIZ_CHUNK_READ_ERROR) {
      return -1;
    }

    if (state == SPEIZ_CHUNK_NONE) {
      if (cursor->block == log->ring.newest_block) {
        return 0;
      }
      cursor->block = speiz_ring_block_after(&log->ring, cursor->block);
      cursor->off = 0;
      continue;
    }

    entry->block = cursor->block;
    entry->payload_off = cursor->off + SPEIZ_CHUNK_HEADER_SIZE;
    entry->boot_id = cursor->boot_id + entry->header.restarts;
    cursor->off += speiz_chunk_size_on_flash(flash, entry->header.payload_size);
    if (state == SPEIZ_CHUNK_VALID && !is_second_copy(cursor, entry)) {
      cursor->last_crc = entry->header.content_crc;
      cursor->last_boot_id = entry->boot_id;
      return 1;
    }
  }
}
