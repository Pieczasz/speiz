/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_RLGR_H
#define SPEIZ_RLGR_H

#include "speiz_bits.h"

/* The most that one put and the finish after it can write: 1 + 15 + 16 + 32 bits. */
#define SPEIZ_RLGR_MAX_BITS 64u

/* Adaptive run-length and Golomb-Rice coding, after H. Malvar, DCC 2006. It writes small numbers in
 * few bits, see docs/how-it-works.md. */
typedef struct speiz_rlgr {
  uint8_t run_level;    /* a full run is 2^(run_level / 8) zeros, no runs below 8 */
  uint8_t number_level; /* the lowest number_level / 8 bits of a number are written as they are */
  uint16_t zeros;       /* writing: zeros in the open run, reading: zeros still to return */
} speiz_rlgr_t;

/* A list of numbers starts with the levels. Clear the struct before the first list, the next ones
 * continue with the levels it has reached. */
void speiz_rlgr_put_levels(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer);
void speiz_rlgr_put(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer, uint32_t number);
void speiz_rlgr_finish(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer);

void speiz_rlgr_get_levels(speiz_rlgr_t *rlgr, speiz_bit_reader_t *reader);
uint32_t speiz_rlgr_get(speiz_rlgr_t *rlgr, speiz_bit_reader_t *reader);

#endif
