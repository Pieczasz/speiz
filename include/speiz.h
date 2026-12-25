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

/* The callbacks return 0 on success. `off` and `len` of prog are multiples of prog_size.
 * - read returns 0 even if the data is damaged, because the checksums notice that. An error means
 * that the flash cannot be reached, and stops the library until it works again.
 * - prog may cross flash pages, and `buf` may be unaligned.
 * - erase sets every byte of the block to 0xFF. */
typedef struct speiz_flash {
  void *ctx;
  uint32_t block_size;  /* at least 64 bytes */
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
