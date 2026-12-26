/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BLOCK_H
#define SPEIZ_BLOCK_H

#include "speiz.h"

#define SPEIZ_BLOCK_HEADER_SIZE 32u
#define SPEIZ_FORMAT_VERSION 1u /* goes up with every change of the format */

typedef struct speiz_block_header {
  uint32_t block_seq;   /* every new block gets the next number, from 1 */
  uint32_t boot_id;     /* the boot number when the block was started */
  uint64_t first_time;  /* the times of the chunks count from here */
  uint32_t schema_hash; /* the application's number for its list of series */
  uint32_t crc;         /* set by speiz_block_header_read */
} speiz_block_header_t;

/* A position on the flash, and the header of its block, because its chunks depend on it. */
typedef struct speiz_place {
  speiz_block_header_t block_header;
  uint32_t block;
  uint32_t off;
} speiz_place_t;

/* The blocks form a ring. */
uint32_t speiz_block_after(const speiz_flash_t *flash, uint32_t block);

/* The block must be erased before. Returns 0, or another number if it cannot be written. */
int speiz_block_header_write(const speiz_flash_t *flash, uint32_t block,
                             const speiz_block_header_t *header);

/* Returns 1, 0 if the block is erased or damaged, or -1 if reading fails or the block was written
 * with another format version or other flash settings. `header` only changes if it returns 1. */
int speiz_block_header_read(const speiz_flash_t *flash, uint32_t block,
                            speiz_block_header_t *header);

/* Moves `place` behind the header of the block with the next higher number. Returns 1, 0 if there
 * is none, or -1. */
int speiz_block_next(const speiz_flash_t *flash, speiz_place_t *place);

#endif
