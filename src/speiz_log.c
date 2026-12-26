/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

#include "speiz_bytes.h"

#include <string.h>

#define NO_BLOCK UINT32_MAX

static bool is_power_of_two(uint32_t number) { return number != 0 && (number & (number - 1)) == 0; }

static bool is_usable(const speiz_flash_t *flash) {
  return flash->block_count >= 2 && is_power_of_two(flash->block_size) &&
         flash->block_size >= SPEIZ_MIN_BLOCK_SIZE && is_power_of_two(flash->prog_size) &&
         flash->prog_size <= SPEIZ_BLOCK_HEADER_SIZE;
}

/* Blocks without a chunk do not count. Starts at the last block, because then most blocks are older
 * than the newest one so far, and their chunks are not read. */
static int find_newest_block(speiz_log_t *log) {
  for (uint32_t block = log->flash->block_count; block-- > 0;) {
    speiz_place_t place = {.block = block, .off = SPEIZ_BLOCK_HEADER_SIZE};
    int found = speiz_block_header_read(log->flash, block, &place.block_header);
    uint32_t seq = place.block_header.block_seq; /* 0 without a valid header */

    if (seq >= log->next_seq) {
      log->next_seq = seq + 1;
    }
    if (seq > log->newest.block_header.block_seq) {
      speiz_chunk_header_t chunk;
      found = speiz_chunk_find(log->flash, &place, &chunk);
      if (found == 1) {
        log->newest = place;
        log->boot_id = chunk.boot_id + 1;
      }
    }
    if (found == -1) {
      return -1;
    }
  }
  return 0;
}

int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash) {
  if (!is_usable(flash)) {
    return -1;
  }
  *log = (speiz_log_t){.newest = {.block = NO_BLOCK, .off = flash->block_size},
                       .flash = flash,
                       .write_off = flash->block_size,
                       .next_seq = 1,
                       .boot_id = 1,
                       .schema_hash = schema_hash};
  if (find_newest_block(log) != 0) {
    return -1;
  }

  speiz_place_t place = log->newest;
  speiz_chunk_header_t chunk;
  int found;
  while ((found = speiz_chunk_find(flash, &place, &chunk)) == 1) {
    log->newest = place;
    log->boot_id = chunk.boot_id + 1;
  }
  if (log->boot_id - place.block_header.boot_id <= SPEIZ_CHUNK_MAX_RESTARTS &&
      place.block_header.schema_hash == schema_hash) {
    log->write_off = place.off;
  }
  return found;
}

static uint32_t block_after(const speiz_flash_t *flash, uint32_t block) {
  return block + 1 < flash->block_count ? block + 1 : 0;
}

/* Erases the block after `place`, but never the newest one. If that fails, there is no room in it.
 * Returns false, and erases nothing, if reading fails. */
static bool start_next_block(speiz_log_t *log, speiz_place_t *place, uint64_t first_time) {
  const speiz_flash_t *flash = log->flash;
  speiz_block_header_t *header = &place->block_header;

  place->off = SPEIZ_BLOCK_HEADER_SIZE;
  place->block = block_after(flash, place->block);
  if (place->block == log->newest.block) {
    place->block = block_after(flash, place->block);
  }
  if (speiz_block_header_read(flash, place->block, header) == -1) {
    return false;
  }

  uint32_t seq = log->next_seq++;
  header->block_seq = seq;
  header->boot_id = log->boot_id;
  header->first_time = first_time;
  header->schema_hash = log->schema_hash;
  bool works = flash->erase(flash->ctx, place->block) == 0 &&
               speiz_block_header_write(flash, place->block, header) == 0 &&
               speiz_block_header_read(flash, place->block, header) == 1 &&
               header->block_seq == seq;
  log->write_off = works ? SPEIZ_BLOCK_HEADER_SIZE : flash->block_size;
  return true;
}

/* Returns false if there is no room, or if a reader would not find the chunk. */
static bool save_chunk(speiz_log_t *log, speiz_place_t *place, speiz_chunk_header_t *header,
                       uint8_t *payload) {
  const speiz_flash_t *flash = log->flash;
  uint32_t off = log->write_off;
  speiz_chunk_header_t found;

  header->second_try = log->write_failed;
  const uint8_t *start = speiz_chunk_put_header(payload, header, &place->block_header);
  uint32_t header_size = (uint32_t)(payload - start);
  uint32_t size = speiz_chunk_size_on_flash(flash, header_size + header->payload_size);

  if (size > flash->block_size - off) {
    return false;
  }
  log->write_off = flash->block_size;
  log->write_failed = true;
  if (flash->prog(flash->ctx, place->block, off, start, size) != 0 ||
      speiz_chunk_find(flash, place, &found) != 1 || found.payload_off != off + header_size) {
    return false;
  }
  log->write_off = place->off;
  log->write_failed = false;
  return true;
}

int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk) {
  const speiz_flash_t *flash = log->flash;
  uint8_t *payload = chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE;
  speiz_place_t place = log->newest;

  if (header->series > SPEIZ_CHUNK_MAX_SERIES ||
      !speiz_chunk_fits(flash, SPEIZ_BLOCK_HEADER_SIZE + SPEIZ_CHUNK_MAX_HEADER_SIZE,
                        header->payload_size)) {
    return -1;
  }
  memset(payload + header->payload_size, ERASED_BYTE, flash->prog_size - 1u);
  header->boot_id = log->boot_id;

  uint32_t failed_blocks = 0;
  while (!save_chunk(log, &place, header, payload)) {
    if (failed_blocks == SPEIZ_LOG_MAX_FAILED_BLOCKS) {
      log->gave_up = true;
    }
    if (log->gave_up || !start_next_block(log, &place, header->first_time)) {
      return -1;
    }
    failed_blocks++;
  }
  log->newest = place;
  return 0;
}

/* Before the first block, because the numbers start at 1. */
speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log) {
  return (speiz_log_cursor_t){.place.off = log->flash->block_size};
}

/* Moves `place` to the block with the next higher number. Returns 1, 0 if there is none, or -1. */
static int next_block(const speiz_flash_t *flash, speiz_place_t *place) {
  speiz_place_t next = {.block_header.block_seq = UINT32_MAX};
  uint32_t seq = place->block_header.block_seq;
  uint32_t block = place->block;

  do {
    speiz_block_header_t header;
    block = block_after(flash, block);
    int found = speiz_block_header_read(flash, block, &header);
    if (found == -1) {
      return -1;
    }
    if (found == 1 && header.block_seq > seq && header.block_seq < next.block_header.block_seq) {
      next = (speiz_place_t){header, block, SPEIZ_BLOCK_HEADER_SIZE};
    }
  } while (block != place->block && next.block_header.block_seq != seq + 1);

  if (next.block_header.block_seq == UINT32_MAX) {
    return 0;
  }
  *place = next;
  return 1;
}

/* Like speiz_chunk_find, but goes on in the next block. */
static int next_chunk(const speiz_flash_t *flash, speiz_place_t *place,
                      speiz_chunk_header_t *header) {
  int found;

  while ((found = speiz_chunk_find(flash, place, header)) == 0) {
    found = next_block(flash, place);
    if (found != 1) {
      return found;
    }
  }
  return found;
}

static bool is_second_copy(const speiz_chunk_header_t *header, const speiz_chunk_header_t *last) {
  return header->second_try && header->series == last->series &&
         header->first_time == last->first_time && header->boot_id == last->boot_id &&
         header->payload_crc == last->payload_crc;
}

int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor,
                   speiz_chunk_header_t *header) {
  int found;

  do {
    found = next_chunk(log->flash, &cursor->place, header);
  } while (found == 1 && is_second_copy(header, &cursor->last));

  if (found == 1) {
    cursor->last = *header;
  }
  return found;
}
