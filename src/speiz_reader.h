/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_READER_H
#define SPEIZ_READER_H

#include "speiz_chunk.h"

/* Reads all chunks, from the oldest to the newest. Never writes. */
typedef struct speiz_reader {
  const speiz_flash_t *flash;
  speiz_place_t place;        /* where to go on */
  speiz_chunk_header_t chunk; /* the one that was found last */
} speiz_reader_t;

/* A reader only works until the next speiz_log_open, which can use block numbers again. */
void speiz_reader_init(speiz_reader_t *reader, const speiz_flash_t *flash);

/* Returns 1, 0 if there is no newer chunk yet, or -1 if the flash cannot be read. After a 1 the
 * payload is in place.block at chunk.payload_off. Chunks can be saved between two calls, but read
 * the payload first, because its block may be erased. */
int speiz_reader_next(speiz_reader_t *reader);

#endif
