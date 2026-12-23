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

/* What a board has to provide. The functions return 0 on success. */
typedef struct speiz_flash {
  void *ctx;
  uint32_t block_size;
  uint32_t block_count;
  uint16_t prog_size; /* smallest unit that can be written, in bytes */
  int (*read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);
  int (*prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);
  int (*erase)(void *ctx, uint32_t block);
} speiz_flash_t;

#ifdef __cplusplus
}
#endif

#endif
