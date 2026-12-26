/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_LOG_H
#define SPEIZ_LOG_H

#include "speiz_chunk.h"

/* After this many failed blocks for one chunk, nothing is written until the next start. */
#define SPEIZ_LOG_MAX_FAILED_BLOCKS 4u

typedef struct speiz_log {
  speiz_place_t newest; /* behind the newest chunk, its block is never erased */
  const speiz_flash_t *flash;
  uint32_t write_off; /* where the next chunk goes, the block size if it needs a new block */
  uint32_t next_seq;
  uint32_t boot_id;
  uint32_t schema_hash;
  bool write_failed; /* the current chunk may be readable already */
  bool gave_up;      /* after too many failed blocks, until the next start */
} speiz_log_t;

typedef struct speiz_log_cursor {
  speiz_place_t place; /* behind the last chunk, in the same block */
  speiz_chunk_header_t last;
} speiz_log_cursor_t;

/* Continues behind the newest chunk. Returns 0, or -1 if the flash settings or the format version
 * are wrong or reading fails. */
int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash);

/* `chunk` is SPEIZ_CHUNK_MAX_HEADER_SIZE free bytes, the payload, then prog_size - 1 free bytes.
 * Sets `boot_id` and `second_try`. Returns 0, or -1 if the chunk is not saved. */
int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk);

/* Starts at the oldest chunk. Do not append while reading. */
speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log);

/* Returns 1, 0 at the end, or -1 if the flash cannot be read. */
int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor,
                   speiz_chunk_header_t *header);

#endif
