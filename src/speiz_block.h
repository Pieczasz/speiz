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
  uint32_t crc; /* filled in by speiz_block_header_decode */
} speiz_block_header_t;

typedef enum speiz_block_state {
  SPEIZ_BLOCK_VALID,
  SPEIZ_BLOCK_NONE, /* erased or damaged */
  SPEIZ_BLOCK_UNSUPPORTED,
  SPEIZ_BLOCK_OTHER_SETTINGS, /* written with another block_size or prog_size */
  SPEIZ_BLOCK_READ_ERROR,
} speiz_block_state_t;

void speiz_block_header_encode(const speiz_flash_t *flash, const speiz_block_header_t *header,
                               uint8_t out[SPEIZ_BLOCK_HEADER_SIZE]);

speiz_block_state_t speiz_block_header_decode(const speiz_flash_t *flash,
                                              const uint8_t in[SPEIZ_BLOCK_HEADER_SIZE],
                                              speiz_block_header_t *header);

bool speiz_block_seq_newer(uint32_t a, uint32_t b);

#endif
