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

/* The callbacks return 0 on success. An error means that the flash cannot be reached. */
typedef struct speiz_flash {
  void *ctx;
  uint32_t block_size;  /* a power of two, and at least SPEIZ_MIN_BLOCK_SIZE bytes */
  uint32_t block_count; /* at least 2, better 4, because blocks wear out */
  uint16_t prog_size;   /* smallest unit that can be written: 1, 2, 4, 8, 16 or 32 bytes */

  /* Damaged data is not an error, the checksums notice it. */
  int (*read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);

  /* `off` and `len` are multiples of prog_size, but the write can cross flash pages. */
  int (*prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);

  /* Afterwards the whole block must read as 0xFF. */
  int (*erase)(void *ctx, uint32_t block);
} speiz_flash_t;

#ifdef __cplusplus
}
#endif

#endif
