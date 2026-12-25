/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_RLGR_H
#define SPEIZ_RLGR_H

#include "speiz_bits.h"

#include <stdbool.h>

/* The most bits that one speiz_rlgr_put and the speiz_rlgr_finish after it can write: 1 to end a
 * run, 15 for its length, 16 ones, and 32 for the number. */
#define SPEIZ_RLGR_MAX_BITS 64u

/* Adaptive run-length and Golomb-Rice coding, after H. Malvar, DCC 2006. Small numbers take few
 * bits and runs of zeros take almost none. The levels follow the data. They are kept in eighths of
 * a bit, so that one unusual number changes little. */
typedef struct speiz_rlgr {
  uint8_t run_level;    /* a full run is 2^(run_level / 8) zeros, no runs below 8 */
  uint8_t number_level; /* the lowest number_level / 8 bits of a number are written as they are */
  uint16_t zeros;       /* writing: zeros in the open run, reading: zeros still to return */
  bool number_after_run;
} speiz_rlgr_t;

/* Writes the levels, so the numbers after it can be read without anything before it. Clear the
 * struct before the first use, and keep it from one start to the next. */
void speiz_rlgr_start(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer);
void speiz_rlgr_put(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer, uint32_t number);
void speiz_rlgr_finish(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer);

void speiz_rlgr_open(speiz_rlgr_t *rlgr, speiz_bit_reader_t *reader);
/* The caller knows how many numbers there are. Reading more returns meaningless numbers. */
uint32_t speiz_rlgr_get(speiz_rlgr_t *rlgr, speiz_bit_reader_t *reader);

#endif
