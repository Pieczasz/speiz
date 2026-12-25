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

/* The callbacks return 0 on success, and only when the work is done. `buf` can have any alignment.
 * - read must return 0 even if the data is damaged, because the checksums notice that. An error
 * means that the flash cannot be reached, and stops the library until it works again.
 * - prog gets an `off` and `len` that are multiples of prog_size, and must handle a write that
 * crosses flash pages.
 * - erase must leave every byte of the block reading as 0xFF.
 * Flash that was written with another block_size or prog_size is refused, and nothing is erased. */
typedef struct speiz_flash {
  void *ctx;
  uint32_t block_size;  /* a power of two, and at least SPEIZ_MIN_BLOCK_SIZE bytes */
  uint32_t block_count; /* at least 2, but then one worn-out block stops saving, so better 4 */
  uint16_t prog_size;   /* smallest unit that can be written: 1, 2, 4, 8, 16 or 32 bytes */
  int (*read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);
  int (*prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);
  int (*erase)(void *ctx, uint32_t block);
} speiz_flash_t;

#ifdef __cplusplus
}
#endif

#endif
