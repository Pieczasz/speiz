/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

#define NO_BLOCK UINT32_MAX /* the block after it is block 0 */

static bool is_power_of_two(uint32_t number) { return number != 0 && (number & (number - 1)) == 0; }

static bool is_usable(const speiz_flash_t *flash) {
  return flash->block_count >= 2 && is_power_of_two(flash->block_size) &&
         flash->block_size >= SPEIZ_MIN_BLOCK_SIZE && flash->block_size <= SPEIZ_MAX_BLOCK_SIZE &&
         is_power_of_two(flash->prog_size) && flash->prog_size <= SPEIZ_BLOCK_HEADER_SIZE;
}

/* Finds `current`, the block that was started last, and `newest_block`, the newest one with a
 * chunk. Goes from the last place to the first, so the chunks of most older blocks are not read. */
static int find_newest(speiz_log_t *log) {
  for (uint32_t block = log->flash->block_count; block-- > 0;) {
    speiz_place_t place = {.block = block, .off = SPEIZ_BLOCK_HEADER_SIZE};
    int found = speiz_block_header_read(log->flash, block, &place.block_header);
    uint32_t seq = place.block_header.block_seq; /* 0 without a valid header */
    uint32_t end = place.off;                    /* of the last chunk */

    if (seq > log->newest_seq) {
      speiz_chunk_header_t chunk;
      while ((found = speiz_chunk_find(log->flash, &place, &chunk)) == 1) {
        end = place.off;
        log->newest_seq = seq;
        log->newest_block = block;
        log->boot_id = chunk.boot_id + 1;
      }
    }
    if (found < 0) {
      return found;
    }
    if (seq > log->current.block_header.block_seq) {
      log->current = place;
      log->current.off = end;
      log->write_off = place.off;
    }
  }
  return 0;
}

/* If the chip does not answer, all blocks look erased. Returns an error then, or 0. */
static int check_answer(const speiz_log_t *log) {
  speiz_block_header_t header;
  int found = 0;

  if (log->newest_seq == 0) {
    return 0; /* no block was found before either, so the chip can be new */
  }
  for (uint32_t block = 0; found == 0 && block < log->flash->block_count; block++) {
    found = speiz_block_header_read(log->flash, block, &header);
  }
  return found == 1 ? 0 : SPEIZ_ERROR_FLASH;
}

int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash) {
  *log = (speiz_log_t){
      .flash = flash, .write_off = flash->block_size, .newest_block = NO_BLOCK, .boot_id = 1};
  int result = is_usable(flash) ? 0 : SPEIZ_ERROR_USAGE;
  uint32_t last_seq = UINT32_MAX;

  /* A block can be missed, because of a damaged byte or a chip that is still starting. So search
   * until nothing newer is found. */
  while (result == 0 && log->current.block_header.block_seq != last_seq) {
    last_seq = log->current.block_header.block_seq;
    result = find_newest(log);
  }
  if (result == 0) {
    result = check_answer(log);
  }
  log->error = (int8_t)result;
  return result;
}

static uint32_t block_to_erase(const speiz_log_t *log, uint32_t last) {
  uint32_t block = speiz_block_after(log->flash, last);
  return block != log->newest_block ? block : speiz_block_after(log->flash, block);
}

/* Erases a block to continue in it. It counts as full if that fails. Returns an error, and erases
 * nothing, if the chip does not answer, or if the block is newer than all that were found. */
static int start_block(speiz_log_t *log, uint32_t block, uint64_t first_time) {
  const speiz_flash_t *flash = log->flash;
  speiz_block_header_t *header = &log->current.block_header;
  speiz_block_header_t found = {0};

  int result = speiz_block_header_read(flash, block, &found);
  if (result == 0) { /* it looks erased */
    result = check_answer(log);
  }
  if (result < 0) {
    return result;
  }
  if (found.block_seq > header->block_seq) {
    log->error = SPEIZ_ERROR_FLASH; /* the next call opens the log again */
    return SPEIZ_ERROR_FLASH;
  }
  header->first_time = first_time;
  header->block_seq++;
  header->boot_id = log->boot_id;
  log->current.block = block;
  log->current.off = SPEIZ_BLOCK_HEADER_SIZE;
  log->write_off = flash->block_size;
  if (flash->erase(flash->ctx, block) != 0) {
    return 0;
  }
  speiz_block_header_write(flash, block, header);
  if (speiz_block_header_read(flash, block, &found) == 1 && found.block_seq == header->block_seq) {
    header->crc = found.crc;
    log->write_off = SPEIZ_BLOCK_HEADER_SIZE;
  }
  return 0;
}

/* Returns false if there is no room, or if a reader would not find exactly this chunk. */
static bool save_chunk(speiz_log_t *log, speiz_chunk_header_t *header, const uint8_t *payload) {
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
  log->newest_seq = log->current.block_header.block_seq;
  log->second_try = false;
  return true;
}

/* If the chunk cannot be saved in the current block, tries the next ones. */
static int save_somewhere(speiz_log_t *log, speiz_chunk_header_t *header, const uint8_t *payload) {
  uint32_t block = log->newest_block;
  uint32_t started_blocks = 0;

  header->boot_id = log->boot_id;
  while (!save_chunk(log, header, payload)) {
    if (started_blocks == SPEIZ_LOG_MAX_FAILED_BLOCKS) {
      return SPEIZ_ERROR_FLASH;
    }
    block = block_to_erase(log, block);
    int result = start_block(log, block, header->first_time);
    if (result != 0) {
      return result;
    }
    started_blocks++;
  }
  return 0;
}

int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, const uint8_t *payload) {
  int result = 0;

  if (log->failed_calls < log->next_try) {
    log->failed_calls++;
    return SPEIZ_ERROR_FLASH;
  }
  if (log->error != 0 || log->newest_seq == 0) { /* it looked empty */
    uint32_t failed_calls = log->failed_calls;
    result = speiz_log_open(log, log->flash);
    log->failed_calls = failed_calls;
  }
  uint32_t last_seq = log->current.block_header.block_seq;
  if (result == 0) {
    result = save_somewhere(log, header, payload);
  }
  if (result == 0) {
    log->failed_calls = 0;
  } else if (log->current.block_header.block_seq != last_seq) {
    log->failed_calls++; /* blocks were erased for nothing */
  }
  log->next_try = log->failed_calls + log->failed_calls / 8;
  return result;
}
