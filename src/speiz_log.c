/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

#include "speiz_bytes.h"

#include <string.h>

/* Later blocks have no chunk yet, so they are used again before older data is erased. */
static void protect(speiz_ring_t *ring, uint32_t block) {
  ring->protected_block = block;
  ring->tried_block = block;
}

static int resume(speiz_log_t *log) {
  speiz_place_t *newest = &log->ring.newest;
  uint32_t end = newest->off;
  speiz_chunk_header_t chunk;
  int found;

  while ((found = speiz_chunk_find(log->ring.flash, newest, &chunk)) == 1) {
    end = newest->off;
    protect(&log->ring, newest->block);
    log->boot_id = chunk.boot_id + 1;
  }
  if (log->boot_id - newest->block_header.boot_id <= SPEIZ_CHUNK_MAX_RESTARTS &&
      newest->block_header.schema_hash == log->schema_hash) {
    log->write_off = newest->off;
  }
  newest->off = end;
  return found;
}

/* The newest block is empty if the power failed during its first chunk. Second copies count here,
 * but speiz_log_next hides them. */
static int find_protected_block(speiz_log_t *log) {
  speiz_log_cursor_t cursor = speiz_log_begin(log);
  int found;

  while ((found = speiz_ring_next_block(&log->ring, &cursor.place)) == 1) {
    found = speiz_chunk_find(log->ring.flash, &cursor.place, &cursor.last);
    if (found == -1) {
      return -1;
    }
    if (found == 1) {
      protect(&log->ring, cursor.place.block);
    }
  }
  return found;
}

int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash) {
  if (speiz_ring_scan(&log->ring, flash) != 0) {
    return -1;
  }
  log->boot_id = log->ring.newest.block_header.boot_id + 1;
  log->schema_hash = schema_hash;
  log->write_off = flash->block_size;
  log->failed_blocks = 0;
  log->write_failed = false;

  if (resume(log) != 0) {
    return -1;
  }
  return log->ring.protected_block == SPEIZ_RING_NO_BLOCK ? find_protected_block(log) : 0;
}

/* Reads the chunk back like a reader does, because a damaged chunk before it could hide it. */
static bool write_chunk(speiz_log_t *log, const uint8_t *chunk, uint32_t size,
                        uint32_t header_size) {
  const speiz_flash_t *flash = log->ring.flash;
  speiz_place_t *newest = &log->ring.newest;
  speiz_chunk_header_t found;

  log->write_failed = true;
  if (flash->prog(flash->ctx, newest->block, log->write_off, chunk, size) != 0 ||
      speiz_chunk_find(flash, newest, &found) != 1 ||
      found.payload_off != log->write_off + header_size) {
    return false;
  }
  log->write_off = newest->off;
  log->failed_blocks = 0;
  log->write_failed = false;
  protect(&log->ring, newest->block);
  return true;
}

int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk) {
  const speiz_flash_t *flash = log->ring.flash;
  uint8_t *payload = chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE;

  if (!speiz_chunk_fits(flash, SPEIZ_CHUNK_MAX_HEADER_SIZE, header->payload_size,
                        flash->block_size - SPEIZ_BLOCK_HEADER_SIZE)) {
    return -1;
  }
  memset(payload + header->payload_size, ERASED_BYTE, flash->prog_size - 1u);
  header->boot_id = log->boot_id;

  while (log->failed_blocks < SPEIZ_LOG_MAX_FAILED_BLOCKS) {
    header->second_try = log->write_failed;
    const uint8_t *start = speiz_chunk_seal(payload, header, &log->ring.newest.block_header);
    uint32_t header_size = (uint32_t)(payload - start);
    uint32_t size = speiz_chunk_size_on_flash(flash, header_size + header->payload_size);

    if (size > flash->block_size - log->write_off) {
      log->write_off = flash->block_size; /* the block may be erased even if this fails */
      int result =
          speiz_ring_advance(&log->ring, log->boot_id, header->first_time, log->schema_hash);
      if (result == -1) {
        return -1;
      }
      if (result == 0) {
        log->write_off = SPEIZ_BLOCK_HEADER_SIZE;
        continue;
      }
    } else if (write_chunk(log, start, size, header_size)) {
      return 0;
    }

    log->write_off = flash->block_size;
    log->failed_blocks++;
  }
  return -1;
}

speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log) {
  /* Half the number range back, so that every block is newer. */
  return (speiz_log_cursor_t){.place = {.block_header.block_seq = log->ring.next_seq - 0x80000000u,
                                        .off = log->ring.flash->block_size}};
}

static bool is_second_copy(const speiz_chunk_header_t *header, const speiz_chunk_header_t *last) {
  return header->second_try && header->series == last->series &&
         header->first_time == last->first_time && header->boot_id == last->boot_id &&
         header->payload_crc == last->payload_crc;
}

int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor,
                   speiz_chunk_header_t *header) {
  const speiz_flash_t *flash = log->ring.flash;
  speiz_place_t *place = &cursor->place;

  for (;;) {
    int found = speiz_chunk_find(flash, place, header);
    if (found == 1) {
      if (!is_second_copy(header, &cursor->last)) {
        cursor->last = *header;
        return 1;
      }
    } else if (found == 0) {
      found = speiz_ring_next_block(&log->ring, place);
    }
    if (found != 1) {
      return found;
    }
  }
}
