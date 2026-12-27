/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_LOG_H
#define SPEIZ_LOG_H

#include "speiz_chunk.h"

/* How many blocks speiz_log_append starts for one chunk. */
#define SPEIZ_LOG_MAX_FAILED_BLOCKS 4u

/* Usually `current` holds the newest chunk. After a power cut or a failed write it can be empty. */
typedef struct speiz_log {
  speiz_place_t current;      /* the block that was started last, behind its last chunk */
  const speiz_flash_t *flash; /* must stay valid */
  uint32_t write_off;         /* where the next chunk goes, the block size if `current` is full */
  uint32_t newest_block;      /* holds the newest chunk, never erased */
  uint32_t newest_seq;        /* its number */
  uint32_t boot_id;
  uint32_t failed_calls; /* in a row, since a block was erased for nothing */
  uint32_t next_try;     /* the flash is left alone until `failed_calls` is this high */
  int8_t error;          /* why the log is closed, 0 if it is open */
  bool second_try;       /* the next chunk may be readable already */
} speiz_log_t;

/* Continues behind the newest chunk. Returns 0 or an error. */
int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash);

/* Saves a chunk, and opens the log before that if it is closed. Sets `boot_id` and `second_try`.
 * Returns 0, or an error if the chunk is not saved. If tries erase blocks for nothing, they get
 * rarer, so that a broken flash does not wear out. */
int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, const uint8_t *payload);

#endif
