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

/* Your flash. speiz uses all of its blocks in turn. The functions return 0 on success. They never
 * get more than 32 bytes at once, and stay inside of the block. */
typedef struct speiz_flash {
  void *ctx;            /* handed to every call, for your own use */
  uint32_t block_size;  /* what one erase clears: a power of two, at least SPEIZ_MIN_BLOCK_SIZE */
  uint32_t block_count; /* at least 2, but then one broken block stops the saving */
  uint16_t prog_size;   /* smallest unit that can be written: 1, 2, 4, 8, 16 or 32 bytes */

  /* Wait while the chip is busy, it may still be erasing from before a restart. A chip that does
   * not answer looks erased, so return an error if you notice that. `off` and `len` can be odd. */
  int (*read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);

  /* Never crosses a multiple of 32, so also not the end of a page. `off` and `len` are multiples of
   * prog_size, and `buf` is aligned to 8 bytes. speiz checks itself what it has written. */
  int (*prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);

  /* Afterwards the whole block must read as 0xFF. */
  int (*erase)(void *ctx, uint32_t block);
} speiz_flash_t;

#define SPEIZ_ERROR_FLASH (-1)  /* the flash does not work now, but go on, speiz tries again */
#define SPEIZ_ERROR_FORMAT (-2) /* written with other flash settings or another version */
#define SPEIZ_ERROR_USAGE (-3)  /* a mistake in the program, like wrong settings */

#ifdef __cplusplus
}
#endif

#endif
