/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_LOG_H
#define SPEIZ_LOG_H

#include "speiz_chunk.h"
#include "speiz_ring.h"

/* Enough for two broken blocks next to each other. If the power failed between them, the second one
 * fails, then both are tried again. */
#define SPEIZ_LOG_MAX_FAILED_BLOCKS 4u

typedef struct speiz_log {
  speiz_ring_t ring;
  uint32_t boot_id;
  uint32_t schema_hash;
  uint32_t write_off; /* the block size if the next chunk needs a new block */
  uint8_t failed_blocks;
  bool write_failed; /* the current chunk may already be in a failed block */
} speiz_log_t;

typedef struct speiz_log_entry {
  speiz_chunk_header_t header;
  uint32_t boot_id;
  uint32_t block;
} speiz_log_entry_t;

typedef struct speiz_log_cursor {
  speiz_place_t place;
  speiz_log_entry_t last;
} speiz_log_cursor_t;

/* Continues the newest block behind everything that is in it. A chunk that was cut off by a power
 * failure stays there, and reading skips it. Returns 0, or -1 for the reasons in speiz_ring_scan.
 * Keeps the pointer to `flash`. */
int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash);

/* `chunk` holds SPEIZ_CHUNK_MAX_HEADER_SIZE free bytes, the payload, and prog_size - 1 free bytes.
 * Blocks that cannot be written are skipped. After SPEIZ_LOG_MAX_FAILED_BLOCKS of them in a row
 * nothing is written until the log is opened again, because a broken connection to the flash would
 * otherwise erase most of the history. Returns 0, or -1 if the chunk is not saved. The same chunk
 * can then be appended again, but if the log was opened or another chunk was appended in between,
 * it may be read twice. A read error right after writing counts as a failed block, so the oldest
 * block can be erased early. Sets `restarts` and `second_try` in the header. */
int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk);

/* Reads from the oldest chunk to the newest. Do not append while reading. */
speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log);

/* Returns 1 if there is another chunk, 0 at the end, -1 if the flash cannot be read. */
int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor, speiz_log_entry_t *entry);

#endif
