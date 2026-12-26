/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_H
#define SPEIZ_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SPEIZ_VERSION_MAJOR 0
#define SPEIZ_VERSION_MINOR 0
#define SPEIZ_VERSION_PATCH 0
#define SPEIZ_VERSION_STRING "0.0.0"

const char *speiz_version(void);

#define SPEIZ_MIN_BLOCK_SIZE 128u

/* The functions return 0 on success. If a block cannot be written, speiz tries another one. */
typedef struct speiz_flash {
  void *ctx;            /* handed to every call, for your own use */
  uint32_t block_size;  /* a power of two, and at least SPEIZ_MIN_BLOCK_SIZE bytes */
  uint32_t block_count; /* at least 2, better 4, because blocks wear out */
  uint16_t prog_size;   /* smallest unit that can be written: 1, 2, 4, 8, 16 or 32 bytes */

  /* `off` and `len` can be odd. Wait here while the chip is busy, after a restart it may still be
   * erasing. Damaged data is not an error, the checksums notice it. But return an error if the chip
   * does not answer (check its ID), because then all its data looks erased. */
  int (*read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);

  /* `off` and `len` are multiples of prog_size. Many chips cannot write across the end of a page,
   * often 256 bytes, so split there. `buf` can start at an odd address, so use memcpy to get whole
   * words from it. */
  int (*prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);

  /* Afterwards the whole block must read as 0xFF. */
  int (*erase)(void *ctx, uint32_t block);
} speiz_flash_t;

#ifdef __cplusplus
}
#endif

#endif
