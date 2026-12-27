/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_H
#define SPEIZ_H

#include <stdbool.h>
#include <stdint.h>

/* speiz keeps the history of sensors on a flash chip, compressed.
 *
 *   speiz_open   finds the history again after a start
 *   speiz_add    takes a sample, which waits in memory until it is saved
 *   speiz_save   saves what waits
 *   speiz_read   copies saved samples, for example to send them to a server
 *
 * - Saved samples survive a power cut at any moment, also while speiz writes or erases. Only the
 *   samples that still wait are lost.
 * - When the flash is full, the oldest samples are overwritten.
 * - If `speiz_t`, `flash` and `memory` survive a sleep, just go on after it, without speiz_open.
 * - Saving can take as long as erasing a block, often 50 ms or more. So never call speiz in an
 *   interrupt. Only one call can run at a time, so several tasks need a lock. */

#ifdef __cplusplus
extern "C" {
#endif

#define SPEIZ_VERSION_MAJOR 0
#define SPEIZ_VERSION_MINOR 0
#define SPEIZ_VERSION_PATCH 0
#define SPEIZ_VERSION_STRING "0.0.0"

const char *speiz_version(void);

typedef struct speiz speiz_t; /* defined at the end of this file */

#define SPEIZ_MIN_BLOCK_SIZE 128u
#define SPEIZ_MAX_BLOCK_SIZE 0x1000000u /* 16 MB, because an id has 24 bits for the offset */

/* Your flash. speiz uses all of its blocks in turn. It does not report other data in them, it just
 * erases it. The functions return 0 on success. They never get more than 32 bytes at once, and stay
 * inside of the block. Each one must first wait while the chip is busy, because it may still be
 * erasing from before a restart. Then it does not have to wait at its end. */
typedef struct speiz_flash {
  void *ctx;            /* handed to every call, for your own use */
  uint32_t block_size;  /* what one erase clears: a power of two, at least SPEIZ_MIN_BLOCK_SIZE */
  uint32_t block_count; /* at least 2, but then one broken block stops the saving */
  uint16_t prog_size;   /* smallest unit that can be written: 1, 2, 4, 8, 16 or 32 bytes */

  /* A chip that does not answer looks erased, so return an error if you notice that. But never
   * return an error because data is damaged, for example by a power cut. speiz finds the damage
   * itself, and an error stops it. `off` and `len` can be odd. */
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

/* Samples wait in `memory` until their series reaches a limit, and are saved together. That needs
 * less flash, but a power cut loses the ones that wait. Set at least one limit, 0 means that there
 * is none.
 *
 *   samples saved at once         1     16     64    256
 *   bytes of flash per sample    13.4   1.9    1.1    0.9
 *   bytes of memory per series    60    100    200    500
 *
 * The flash is an average of 92 real series, noisy ones need up to 2 bytes more. The memory is
 * enough for 9 of 10. If it is full, the fullest series is saved.
 * speiz_open copies the settings, but `flash` and `memory` must stay valid. */
typedef struct speiz_config {
  const speiz_flash_t *flash;
  void *memory;                /* at any address, shared by all series. NULL if you only read */
  uint32_t memory_size;        /* the sum for all series */
  uint32_t save_after_samples; /* 1 saves every sample at once, never more than 256 wait */
  uint64_t save_after_time;    /* how old the first waiting sample can get, in the unit of `time` */
} speiz_config_t;

typedef struct speiz_sample {
  uint64_t id; /* never 0, and goes up with every saved sample, also after a restart */
  uint64_t time;
  int32_t value;
  uint32_t series;
  uint32_t boot; /* goes up after a restart, for clocks that start at 0 again */
} speiz_sample_t;

/* Finds the history on the flash. What waited in `memory` before is lost. After SPEIZ_ERROR_FLASH
 * just go on. After another error every call returns it, until you open it again.
 * To start again, also after SPEIZ_ERROR_FORMAT, erase all blocks with your own function and then
 * open it. The ids start from the beginning, so forget the old ones. */
int speiz_open(speiz_t *speiz, const speiz_config_t *config);

/* Adds a sample, then saves every series that has reached a limit. speiz has no clock, so nothing
 * is saved between two calls. `series` is your number for the sensor, from 0 to 126. `time` can
 * have any unit, but the same for all series, and it may go back. Seconds need the least flash.
 * 0 means that speiz has the sample, also if it cannot save it yet. After an error it was not
 * taken. */
int speiz_add(speiz_t *speiz, uint32_t series, uint64_t time, int32_t value);

/* Saves everything that waits. 0 means that all of it is on flash. After an error it still waits,
 * but up to 4 of the oldest blocks can be lost. */
int speiz_save(speiz_t *speiz);

/* Copies saved samples, the ones behind the id `after`. Start with 0, then use the id of the last
 * sample. Returns how many, at most `max_samples`, and only 0 means that there are no more. Each
 * series comes in order, but the series are mixed.
 * If `after` was overwritten or erased, it goes on with the oldest sample. After flash errors a
 * sample can come twice, with two ids. */
int speiz_read(const speiz_t *speiz, uint64_t after, speiz_sample_t *samples, uint32_t max_samples);

/* Only speiz uses the rest of this file. It is here so that a program can create a speiz_t. */

typedef struct speiz_block_header {
  uint64_t first_time; /* the times of the chunks count from here */
  uint32_t block_seq;  /* every new block gets the next number, from 1 */
  uint32_t boot_id;    /* the boot number when the block was started */
  uint32_t crc;        /* set by speiz_block_header_read */
} speiz_block_header_t;

/* A position on the flash, and the header of its block, because its chunks depend on it. */
typedef struct speiz_place {
  speiz_block_header_t block_header;
  uint32_t block;
  uint32_t off;
} speiz_place_t;

/* Usually `current` holds the newest chunk. After a power cut or a failed write it can be empty. */
typedef struct speiz_log {
  speiz_place_t current;      /* the block that was started last, behind its last chunk */
  const speiz_flash_t *flash; /* NULL if the log was never opened */
  uint32_t write_off;         /* where the next chunk goes, the block size if `current` is full */
  uint32_t newest_block;      /* holds the newest chunk, never erased */
  uint32_t newest_seq;        /* its number */
  uint32_t boot_id;
  uint32_t failed_calls; /* in a row, since a block was erased for nothing */
  uint32_t next_try;     /* the flash is left alone until `failed_calls` is this high */
  int8_t error;          /* why the log is closed, 0 if it is open */
  bool second_try;       /* the next chunk may be readable already */
} speiz_log_t;

/* Where samples wait until they are saved. */
typedef struct speiz_slots {
  uint8_t *memory;
  uint32_t size;
  uint32_t used;
  uint32_t max_payload; /* the largest one that fits in a block */
} speiz_slots_t;

struct speiz {
  speiz_log_t log;
  uint64_t save_after_time;
  uint32_t save_after_samples;
  speiz_slots_t slots;
};

#ifdef __cplusplus
}
#endif

#endif
