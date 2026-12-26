/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BLOCK_H
#define SPEIZ_BLOCK_H

#include "speiz.h"

#define SPEIZ_BLOCK_HEADER_SIZE 32u
#define SPEIZ_FORMAT_VERSION 1u

typedef struct speiz_block_header {
  uint32_t block_seq;
  uint32_t boot_id;
  uint64_t first_time;
  uint32_t schema_hash;
  uint32_t crc; /* set by speiz_block_header_read */
} speiz_block_header_t;

/* The block has to be erased. Returns 0, or another number if it cannot be written. */
int speiz_block_header_write(const speiz_flash_t *flash, uint32_t block,
                             const speiz_block_header_t *header);

/* Returns 1, 0 if the block is erased or damaged, or -1 if reading fails or the block was written
 * with another format version or other flash settings. `header` only changes if it returns 1. */
int speiz_block_header_read(const speiz_flash_t *flash, uint32_t block,
                            speiz_block_header_t *header);

#endif
