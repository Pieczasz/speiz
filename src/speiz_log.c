/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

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
  *log = (speiz_log_t){.newest = {.block = NO_BLOCK, .off = flash->block_size},
                       .flash = flash,
                       .write_off = flash->block_size,
                       .next_seq = 1,
                       .boot_id = 1,
                       .schema_hash = schema_hash};
  if (!is_usable(flash) || find_newest_block(log) != 0) {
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
  log->is_open = found == 0;
  return found;
}

/* Erases the block after `place`, but never the newest one. If that fails, there is no room in it.
 * Returns false, and erases nothing, if reading fails. */
static bool start_next_block(speiz_log_t *log, speiz_place_t *place, uint64_t first_time) {
  const speiz_flash_t *flash = log->flash;
  speiz_block_header_t *header = &place->block_header;

  place->off = SPEIZ_BLOCK_HEADER_SIZE;
  place->block = speiz_block_after(flash, place->block);
  if (place->block == log->newest.block) {
    place->block = speiz_block_after(flash, place->block);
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
  speiz_chunk_header_t found;

  header->second_try = log->write_failed;
  int written = speiz_chunk_write(flash, place, log->write_off, header, payload);
  if (written == 0) {
    return false;
  }
  log->write_off = flash->block_size;
  log->write_failed = true;
  if (written == -1 || speiz_chunk_find(flash, place, &found) != 1 ||
      found.payload_off != header->payload_off) {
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

  if (!log->is_open || header->series > SPEIZ_CHUNK_MAX_SERIES ||
      !speiz_chunk_fits(flash, SPEIZ_BLOCK_HEADER_SIZE + SPEIZ_CHUNK_MAX_HEADER_SIZE,
                        header->payload_size)) {
    return -1;
  }
  header->boot_id = log->boot_id;

  uint32_t failed_blocks = 0;
  while (!save_chunk(log, &place, header, payload)) {
    if (failed_blocks++ == SPEIZ_LOG_MAX_FAILED_BLOCKS) {
      log->is_open = false;
      return -1;
    }
    if (!start_next_block(log, &place, header->first_time)) {
      return -1;
    }
  }
  log->newest = place;
  return 0;
}
