/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_READER_H
#define SPEIZ_READER_H

#include "speiz_chunk.h"

/* Reads all chunks, from the oldest to the newest. Never writes. */
typedef struct speiz_reader {
  const speiz_flash_t *flash;
  speiz_place_t place;        /* behind `chunk`, in the same block */
  speiz_chunk_header_t chunk; /* the one that was found last */
} speiz_reader_t;

void speiz_reader_init(speiz_reader_t *reader, const speiz_flash_t *flash);

/* Returns 1, 0 if there is no newer chunk yet, or -1 if the flash cannot be read. Chunks can be
 * saved between two calls. */
int speiz_reader_next(speiz_reader_t *reader);

#endif
