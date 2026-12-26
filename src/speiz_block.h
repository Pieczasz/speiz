/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BLOCK_H
#define SPEIZ_BLOCK_H

#include "speiz.h"

#include <stdbool.h>

#define SPEIZ_BLOCK_HEADER_SIZE 32u
#define SPEIZ_FORMAT_MAJOR 0u
#define SPEIZ_FORMAT_MINOR 2u

typedef struct speiz_block_header {
  uint32_t block_seq;
  uint32_t boot_id;
  uint64_t first_time;
  uint32_t schema_hash;
  uint32_t crc; /* set by speiz_block_header_read */
} speiz_block_header_t;

typedef enum speiz_block_state {
  SPEIZ_BLOCK_VALID,
  SPEIZ_BLOCK_NONE, /* erased or damaged */
  SPEIZ_BLOCK_UNSUPPORTED,
  SPEIZ_BLOCK_OTHER_SETTINGS,
  SPEIZ_BLOCK_READ_ERROR,
} speiz_block_state_t;

/* The block has to be erased. Returns 0, or another number if it cannot be written. */
int speiz_block_header_write(const speiz_flash_t *flash, uint32_t block,
                             const speiz_block_header_t *header);

/* `header` only changes if the block is valid. */
speiz_block_state_t speiz_block_header_read(const speiz_flash_t *flash, uint32_t block,
                                            speiz_block_header_t *header);

bool speiz_block_seq_newer(uint32_t a, uint32_t b);

#endif
