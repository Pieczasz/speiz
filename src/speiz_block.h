/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BLOCK_H
#define SPEIZ_BLOCK_H

#include <stdbool.h>
#include <stdint.h>

#define SPEIZ_BLOCK_HEADER_SIZE 32u
#define SPEIZ_FORMAT_MAJOR 0u
#define SPEIZ_FORMAT_MINOR 1u

typedef struct speiz_block_header {
  uint32_t block_seq;
  uint32_t boot_id;
  uint64_t t_base;
  uint32_t schema_hash;
} speiz_block_header_t;

/* UNSUPPORTED is separate from CORRUPT so that data from a newer speiz is never erased as junk. */
typedef enum speiz_block_state {
  SPEIZ_BLOCK_VALID,
  SPEIZ_BLOCK_ERASED,
  SPEIZ_BLOCK_CORRUPT,
  SPEIZ_BLOCK_UNSUPPORTED,
} speiz_block_state_t;

void speiz_block_header_encode(const speiz_block_header_t *header,
                               uint8_t out[SPEIZ_BLOCK_HEADER_SIZE]);

speiz_block_state_t speiz_block_header_decode(const uint8_t in[SPEIZ_BLOCK_HEADER_SIZE],
                                              speiz_block_header_t *header);

bool speiz_block_seq_newer(uint32_t a, uint32_t b);

#endif
