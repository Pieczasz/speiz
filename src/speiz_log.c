/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

#include "speiz_bytes.h"

#include <string.h>

static int resume(speiz_log_t *log) {
  speiz_ring_t *ring = &log->ring;
  speiz_place_t place = ring->newest;
  speiz_chunk_header_t chunk;
  uint8_t restarts = 0;
  int found;

  while ((found = speiz_chunk_find(ring->flash, &place, &chunk)) == 1) {
    ring->newest.off = place.off;
    restarts = chunk.restarts;
  }
  log->boot_id += restarts;
  if (restarts < SPEIZ_CHUNK_MAX_RESTARTS && place.block_header.schema_hash == log->schema_hash) {
    log->write_off = place.off;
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
  return log->ring.empty ? 0 : resume(log);
}

/* A chunk only counts as saved if the reader finds it where it was written. The bytes can be right
 * and still be skipped: if an older chunk was cut off shortly before its end, the first bytes of
 * this one can complete it, and then the reader goes on behind the older one. */
static bool write_chunk(speiz_log_t *log, const uint8_t *chunk, uint32_t size,
                        uint32_t payload_off) {
  const speiz_flash_t *flash = log->ring.flash;
  speiz_place_t *newest = &log->ring.newest;
  speiz_chunk_header_t found;

  log->write_failed = true;
  if (flash->prog(flash->ctx, newest->block, log->write_off, chunk, size) != 0 ||
      speiz_chunk_find(flash, newest, &found) != 1 || found.payload_off != payload_off) {
    return false;
  }
  log->write_off = newest->off;
  log->failed_blocks = 0;
  log->write_failed = false;
  return true;
}

int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk) {
  const speiz_flash_t *flash = log->ring.flash;
  const speiz_block_header_t *block_header = &log->ring.newest.block_header;
  uint8_t *payload = chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE;

  if (!speiz_chunk_fits(flash, SPEIZ_CHUNK_MAX_HEADER_SIZE, header->payload_size,
                        flash->block_size - SPEIZ_BLOCK_HEADER_SIZE)) {
    return -1;
  }
  memset(payload + header->payload_size, ERASED_BYTE, flash->prog_size - 1u);

  while (log->failed_blocks < SPEIZ_LOG_MAX_FAILED_BLOCKS) {
    header->restarts = (uint8_t)(log->boot_id - block_header->boot_id);
    header->second_try = log->write_failed;
    const uint8_t *start = speiz_chunk_seal(chunk, header, block_header);
    uint32_t header_size = (uint32_t)(payload - start);
    uint32_t size = speiz_chunk_size_on_flash(flash, header_size + header->payload_size);

    if (size > flash->block_size - log->write_off) {
      int result =
          speiz_ring_advance(&log->ring, log->boot_id, header->first_time, log->schema_hash);
      if (result == -1) {
        return -1;
      }
      if (result == 0) {
        log->write_off = SPEIZ_BLOCK_HEADER_SIZE;
        continue;
      }
    } else if (write_chunk(log, start, size, log->write_off + header_size)) {
      return 0;
    }

    log->write_off = flash->block_size;
    log->failed_blocks++;
  }
  return -1;
}

speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log) {
  /* Half the number range back, so that every block of the ring counts as newer. */
  return (speiz_log_cursor_t){.place = {.block_header.block_seq = log->ring.next_seq - 0x80000000u,
                                        .block = log->ring.next_block}};
}

static int enter_block(const speiz_flash_t *flash, speiz_place_t *place) {
  speiz_block_header_t header;
  speiz_block_state_t state = speiz_ring_read_header(flash, place->block, &header);

  if (state == SPEIZ_BLOCK_READ_ERROR) {
    return -1;
  }
  /* A block that could not be erased keeps its old header, long after its neighbours moved on. */
  if (state == SPEIZ_BLOCK_VALID &&
      speiz_block_seq_newer(header.block_seq, place->block_header.block_seq)) {
    place->block_header = header;
    place->off = SPEIZ_BLOCK_HEADER_SIZE;
  } else {
    place->off = flash->block_size;
  }
  return 0;
}

static bool is_second_copy(const speiz_log_entry_t *entry, const speiz_log_entry_t *last) {
  return entry->header.second_try && entry->header.series == last->header.series &&
         entry->header.first_time == last->header.first_time &&
         entry->header.payload_crc == last->header.payload_crc && entry->boot_id == last->boot_id;
}

int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor, speiz_log_entry_t *entry) {
  const speiz_flash_t *flash = log->ring.flash;
  speiz_place_t *place = &cursor->place;

  if (log->ring.empty) {
    return 0;
  }

  for (;;) {
    if (place->off == 0 && enter_block(flash, place) != 0) {
      return -1;
    }
    int found = speiz_chunk_find(flash, place, &entry->header);
    if (found == -1) {
      return -1;
    }

    if (found == 0) {
      if (place->block == log->ring.newest.block) {
        return 0;
      }
      place->block = speiz_ring_block_after(&log->ring, place->block);
      place->off = 0;
      continue;
    }

    entry->block = place->block;
    entry->boot_id = place->block_header.boot_id + entry->header.restarts;
    if (!is_second_copy(entry, &cursor->last)) {
      cursor->last = *entry;
      return 1;
    }
  }
}
