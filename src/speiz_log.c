/* SPDX-License-Identifier: MIT */
#include "speiz_log.h"

#include "speiz_bytes.h"

#include <string.h>

#define NO_BLOCK UINT32_MAX
#define WRITE_FAILED 1

static bool is_power_of_two(uint32_t number) { return number != 0 && (number & (number - 1)) == 0; }

static bool is_usable(const speiz_flash_t *flash) {
  return flash->block_count >= 2 && is_power_of_two(flash->block_size) &&
         flash->block_size >= SPEIZ_MIN_BLOCK_SIZE && is_power_of_two(flash->prog_size) &&
         flash->prog_size <= SPEIZ_BLOCK_HEADER_SIZE;
}

static uint32_t block_after(const speiz_flash_t *flash, uint32_t block) {
  return block + 1 < flash->block_count ? block + 1 : 0;
}

static void set_newest(speiz_log_t *log, uint32_t block, const speiz_block_header_t *header) {
  log->newest.block_header = *header;
  log->newest.block = block;
  log->newest.off = SPEIZ_BLOCK_HEADER_SIZE;
  log->tried_block = block;
  log->next_seq = header->block_seq + 1;
}

static int find_newest_block(speiz_log_t *log) {
  for (uint32_t block = 0; block < log->flash->block_count; block++) {
    speiz_block_header_t header;
    int found = speiz_block_header_read(log->flash, block, &header);

    if (found == -1) {
      return -1;
    }
    if (found == 1 && header.block_seq > log->newest.block_header.block_seq) {
      set_newest(log, block, &header);
    }
  }
  return 0;
}

/* Moves `place` to the block with the next higher number. It is not always the next one on the
 * chip, because some blocks are skipped. Returns 1, 0 if there is none, or -1. */
static int next_block(const speiz_flash_t *flash, speiz_place_t *place) {
  uint32_t seq = place->block_header.block_seq;
  uint32_t next_seq = UINT32_MAX;
  uint32_t block = place->block;
  uint32_t next = NO_BLOCK;

  do {
    speiz_block_header_t header;
    block = block_after(flash, block);
    int found = speiz_block_header_read(flash, block, &header);

    if (found == -1) {
      return -1;
    }
    if (found == 1 && header.block_seq > seq && header.block_seq < next_seq) {
      next_seq = header.block_seq;
      next = block;
    }
  } while (block != place->block && next_seq != seq + 1);
  if (next == NO_BLOCK) {
    return 0;
  }
  if (speiz_block_header_read(flash, next, &place->block_header) != 1) {
    return -1;
  }
  place->block = next;
  place->off = SPEIZ_BLOCK_HEADER_SIZE;
  return 1;
}

/* Later blocks have no chunk yet, so they are used again before older data is erased. */
static void protect(speiz_log_t *log, uint32_t block) {
  log->protected_block = block;
  log->tried_block = block;
}

static int resume(speiz_log_t *log) {
  uint32_t end = log->newest.off;
  speiz_chunk_header_t chunk;
  int found;

  while ((found = speiz_chunk_find(log->flash, &log->newest, &chunk)) == 1) {
    end = log->newest.off;
    protect(log, log->newest.block);
    log->boot_id = chunk.boot_id + 1;
  }
  if (log->boot_id - log->newest.block_header.boot_id <= SPEIZ_CHUNK_MAX_RESTARTS &&
      log->newest.block_header.schema_hash == log->schema_hash) {
    log->write_off = log->newest.off;
  }
  log->newest.off = end;
  return found;
}

/* The newest block is empty if the power failed during its first chunk. Second copies count here,
 * but speiz_log_next hides them. */
static int find_protected_block(speiz_log_t *log) {
  speiz_log_cursor_t cursor = speiz_log_begin(log);
  int found;

  while ((found = next_block(log->flash, &cursor.place)) == 1) {
    found = speiz_chunk_find(log->flash, &cursor.place, &cursor.last);
    if (found == -1) {
      return -1;
    }
    if (found == 1) {
      protect(log, cursor.place.block);
    }
  }
  return found;
}

int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash) {
  if (!is_usable(flash)) {
    return -1;
  }
  *log = (speiz_log_t){.newest = {.block = NO_BLOCK, .off = flash->block_size},
                       .flash = flash,
                       .protected_block = NO_BLOCK,
                       .tried_block = NO_BLOCK,
                       .next_seq = 1,
                       .schema_hash = schema_hash,
                       .write_off = flash->block_size};
  if (find_newest_block(log) != 0) {
    return -1;
  }
  log->boot_id = log->newest.block_header.boot_id + 1;
  if (resume(log) != 0) {
    return -1;
  }
  return log->protected_block == NO_BLOCK ? find_protected_block(log) : 0;
}

static uint32_t block_to_erase(const speiz_log_t *log) {
  uint32_t block = block_after(log->flash, log->tried_block);
  return block != log->protected_block ? block : block_after(log->flash, block);
}

/* Starts a new block, in place of the oldest one if the ring is full. Returns 0, WRITE_FAILED if
 * the next call will try another block, or -1. */
static int start_block(speiz_log_t *log, uint64_t first_time) {
  const speiz_flash_t *flash = log->flash;
  uint32_t block = block_to_erase(log);
  speiz_block_header_t header;

  /* Nothing may be erased while the flash cannot be reached. */
  if (speiz_block_header_read(flash, block, &header) == -1) {
    return -1;
  }
  header = (speiz_block_header_t){.block_seq = log->next_seq,
                                  .boot_id = log->boot_id,
                                  .first_time = first_time,
                                  .schema_hash = log->schema_hash};

  if (flash->erase(flash->ctx, block) == 0 &&
      speiz_block_header_write(flash, block, &header) == 0) {
    int found = speiz_block_header_read(flash, block, &header);
    if (found == -1) {
      return -1;
    }
    if (found == 1 && header.block_seq == log->next_seq) {
      set_newest(log, block, &header);
      return 0;
    }
  }

  /* The block may still hold a valid header with this number. */
  log->tried_block = block;
  log->next_seq++;
  return WRITE_FAILED;
}

/* Reads the chunk back like a reader does, because a damaged chunk before it could hide it. */
static bool write_chunk(speiz_log_t *log, const uint8_t *chunk, uint32_t size,
                        uint32_t header_size) {
  const speiz_flash_t *flash = log->flash;
  speiz_chunk_header_t found;

  log->write_failed = true;
  if (flash->prog(flash->ctx, log->newest.block, log->write_off, chunk, size) != 0 ||
      speiz_chunk_find(flash, &log->newest, &found) != 1 ||
      found.payload_off != log->write_off + header_size) {
    return false;
  }
  log->write_off = log->newest.off;
  log->failed_blocks = 0;
  log->write_failed = false;
  protect(log, log->newest.block);
  return true;
}

int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk) {
  const speiz_flash_t *flash = log->flash;
  uint8_t *payload = chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE;

  if (header->series > SPEIZ_CHUNK_MAX_SERIES ||
      !speiz_chunk_fits(flash, SPEIZ_BLOCK_HEADER_SIZE + SPEIZ_CHUNK_MAX_HEADER_SIZE,
                        header->payload_size)) {
    return -1;
  }
  memset(payload + header->payload_size, ERASED_BYTE, flash->prog_size - 1u);
  header->boot_id = log->boot_id;

  while (log->failed_blocks < SPEIZ_LOG_MAX_FAILED_BLOCKS) {
    header->second_try = log->write_failed;
    const uint8_t *start = speiz_chunk_put_header(payload, header, &log->newest.block_header);
    uint32_t header_size = (uint32_t)(payload - start);
    uint32_t size = speiz_chunk_size_on_flash(flash, header_size + header->payload_size);

    if (size > flash->block_size - log->write_off) {
      log->write_off = flash->block_size; /* the block may be erased even if this fails */
      int result = start_block(log, header->first_time);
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

/* Behind block number 0, because the numbers start at 1. */
speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log) {
  return (speiz_log_cursor_t){.place.off = log->flash->block_size};
}

static bool is_second_copy(const speiz_chunk_header_t *header, const speiz_chunk_header_t *last) {
  return header->second_try && header->series == last->series &&
         header->first_time == last->first_time && header->boot_id == last->boot_id &&
         header->payload_crc == last->payload_crc;
}

int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor,
                   speiz_chunk_header_t *header) {
  for (;;) {
    int found = speiz_chunk_find(log->flash, &cursor->place, header);
    if (found == 1) {
      if (!is_second_copy(header, &cursor->last)) {
        cursor->last = *header;
        return 1;
      }
    } else if (found == 0) {
      found = next_block(log->flash, &cursor->place);
    }
    if (found != 1) {
      return found;
    }
  }
}
