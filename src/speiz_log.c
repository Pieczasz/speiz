/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

#define NO_BLOCK UINT32_MAX /* the block after it is block 0 */

static bool is_power_of_two(uint32_t number) { return number != 0 && (number & (number - 1)) == 0; }

static bool is_usable(const speiz_flash_t *flash) {
  return flash->block_count >= 2 && is_power_of_two(flash->block_size) &&
         flash->block_size >= SPEIZ_MIN_BLOCK_SIZE && is_power_of_two(flash->prog_size) &&
         flash->prog_size <= SPEIZ_BLOCK_HEADER_SIZE;
}

/* Finds `current`, the block that was started last, and `newest_block`, the newest one with a
 * chunk. Goes from the last place to the first, so the chunks of most older blocks are not read. */
static int find_newest(speiz_log_t *log) {
  uint32_t newest_seq = 0;

  for (uint32_t block = log->flash->block_count; block-- > 0;) {
    speiz_place_t place = {.block = block, .off = SPEIZ_BLOCK_HEADER_SIZE};
    int found = speiz_block_header_read(log->flash, block, &place.block_header);
    uint32_t seq = place.block_header.block_seq; /* 0 without a valid header */
    uint32_t end = place.off;                    /* of the last chunk */

    if (seq > newest_seq) {
      speiz_chunk_header_t chunk;
      while ((found = speiz_chunk_find(log->flash, &place, &chunk)) == 1) {
        end = place.off;
        newest_seq = seq;
        log->newest_block = block;
        log->boot_id = chunk.boot_id + 1;
      }
    }
    if (found == -1) {
      return -1;
    }
    if (seq >= log->next_seq) {
      log->next_seq = seq + 1;
      log->current = place;
      log->current.off = end;
      log->write_off = place.off;
    }
  }
  return 0;
}

int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash) {
  *log = (speiz_log_t){.flash = flash,
                       .write_off = flash->block_size,
                       .newest_block = NO_BLOCK,
                       .next_seq = 1,
                       .boot_id = 1,
                       .schema_hash = schema_hash};
  if (!is_usable(flash) || find_newest(log) != 0) {
    return -1;
  }
  const speiz_block_header_t *header = &log->current.block_header;
  if (log->boot_id - header->boot_id > SPEIZ_CHUNK_MAX_RESTARTS ||
      header->schema_hash != schema_hash) {
    log->write_off = flash->block_size;
  }
  log->is_open = true;
  return 0;
}

static uint32_t block_to_erase(const speiz_log_t *log, uint32_t last) {
  uint32_t block = speiz_block_after(log->flash, last);
  return block != log->newest_block ? block : speiz_block_after(log->flash, block);
}

/* Erases a block to continue in it. It counts as full if that fails. Returns false, and erases
 * nothing, if reading fails or if speiz_log_open has missed this block. */
static bool start_block(speiz_log_t *log, uint32_t block, uint64_t first_time) {
  const speiz_flash_t *flash = log->flash;
  speiz_block_header_t header = {0};

  if (speiz_block_header_read(flash, block, &header) == -1) {
    return false;
  }
  if (header.block_seq >= log->next_seq) {
    log->is_open = false;
    return false;
  }
  header = (speiz_block_header_t){.block_seq = log->next_seq++,
                                  .boot_id = log->boot_id,
                                  .first_time = first_time,
                                  .schema_hash = log->schema_hash};
  log->current = (speiz_place_t){header, block, SPEIZ_BLOCK_HEADER_SIZE};
  bool works = flash->erase(flash->ctx, block) == 0 &&
               speiz_block_header_write(flash, block, &header) == 0 &&
               speiz_block_header_read(flash, block, &log->current.block_header) == 1 &&
               log->current.block_header.block_seq == header.block_seq;
  log->write_off = works ? SPEIZ_BLOCK_HEADER_SIZE : flash->block_size;
  return true;
}

/* Returns false if there is no room, or if a reader would not find exactly this chunk. */
static bool save_chunk(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *payload) {
  speiz_chunk_header_t found;

  header->second_try = log->second_try;
  if (!speiz_chunk_write(log->flash, &log->current, log->write_off, header, payload)) {
    return false;
  }
  /* Both stay like this if the chunk is not found. */
  log->write_off = log->flash->block_size;
  log->second_try = true;
  if (speiz_chunk_find(log->flash, &log->current, &found) != 1 ||
      found.payload_off != header->payload_off || found.payload_crc != header->payload_crc) {
    return false;
  }
  log->write_off = log->current.off;
  log->newest_block = log->current.block;
  log->second_try = false;
  return true;
}

int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk) {
  uint8_t *payload = chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE;
  uint32_t block = log->newest_block;
  uint32_t started_blocks = 0;

  if (!log->is_open || header->series > SPEIZ_CHUNK_MAX_SERIES ||
      !speiz_chunk_fits(log->flash, SPEIZ_BLOCK_HEADER_SIZE + SPEIZ_CHUNK_MAX_HEADER_SIZE,
                        header->payload_size)) {
    return -1;
  }
  header->boot_id = log->boot_id;
  while (!save_chunk(log, header, payload)) {
    if (started_blocks == SPEIZ_LOG_MAX_FAILED_BLOCKS) {
      log->is_open = false;
      return -1;
    }
    block = block_to_erase(log, block);
    if (!start_block(log, block, header->first_time)) {
      return -1;
    }
    started_blocks++;
  }
  return 0;
}
