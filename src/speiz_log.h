/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_LOG_H
#define SPEIZ_LOG_H

#include "speiz_chunk.h"
#include "speiz_ring.h"

#define SPEIZ_LOG_MAX_FAILED_BLOCKS 3u

typedef struct speiz_log {
  speiz_ring_t ring;
  uint32_t boot_id;
  uint32_t schema_hash;
  uint32_t write_off; /* the block size if the next chunk needs a new block */
  uint32_t failed_blocks;
  bool write_failed; /* the current chunk may already be in a failed block */
} speiz_log_t;

typedef struct speiz_log_cursor {
  uint32_t block;
  uint32_t off; /* 0 before the block header is read */
  uint32_t boot_id;
  uint32_t block_seq;
  uint32_t last_crc;
  uint32_t last_boot_id;
} speiz_log_cursor_t;

typedef struct speiz_log_entry {
  speiz_chunk_header_t header;
  uint32_t boot_id;
  uint32_t block;
  uint32_t payload_off;
} speiz_log_entry_t;

/* Continues the newest block only if every chunk in it is valid and the rest is erased, so a chunk
 * that was cut off by a power failure is always the last one in its block. Returns 0, or -1 if the
 * flash settings are unusable or the flash cannot be read. Keeps the pointer to `flash`. */
int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash, uint32_t schema_hash);

/* `chunk` holds SPEIZ_CHUNK_HEADER_SIZE free bytes, the payload, and room to round the size up to a
 * whole program unit. Blocks that cannot be written are skipped. After SPEIZ_LOG_MAX_FAILED_BLOCKS
 * of them in a row nothing is written until the log is opened again, because a broken connection to
 * the flash would otherwise erase most of the history. Returns 0, or -1 if the chunk is not saved.
 * The same chunk can then be appended again, but if the log was opened or another chunk was
 * appended in between, it may be read twice. Sets the last two fields of the header. */
int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, uint8_t *chunk);

/* Reads from the oldest chunk to the newest. Do not append while reading. */
speiz_log_cursor_t speiz_log_begin(const speiz_log_t *log);

/* Returns 1 if there is another chunk, 0 at the end, -1 if the flash cannot be read. */
int speiz_log_next(const speiz_log_t *log, speiz_log_cursor_t *cursor, speiz_log_entry_t *entry);

#endif
