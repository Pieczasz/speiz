/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_READER_H
#define SPEIZ_READER_H

#include "speiz_log.h"

/* Reads all chunks, from the oldest to the newest. Never writes. */
typedef struct speiz_reader {
  const speiz_flash_t *flash;
  speiz_place_t place;        /* where to go on */
  speiz_chunk_header_t chunk; /* the one that was found last */
  uint32_t end_seq;           /* only blocks with a lower number are read */
} speiz_reader_t;

/* A reader only works until the log is opened again, because then block numbers can come again. */
void speiz_reader_init(speiz_reader_t *reader, const speiz_flash_t *flash);

/* Starts with the chunk at `off` in the block with this number, or if the block is gone, with the
 * next one. Does not read blocks that are newer than the last saved chunk. Returns 1, 0 if there is
 * nothing, or an error. */
int speiz_reader_start(speiz_reader_t *reader, const speiz_log_t *log, uint32_t block_seq,
                       uint32_t off);

/* Returns 1, 0 if there is no newer chunk yet, or an error. After a 1 the payload is in place.block
 * at chunk.payload_off. Chunks can be saved between two calls, but read the payload first, because
 * its block may be erased. */
int speiz_reader_next(speiz_reader_t *reader);

#endif
