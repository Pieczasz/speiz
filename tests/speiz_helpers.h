/* SPDX-License-Identifier: MIT */
/* A history on a small chip, and a list of the samples that should be in it. */
#ifndef SPEIZ_HELPERS_H
#define SPEIZ_HELPERS_H

#include "flash_ram.h"
#include "speiz.h"
#include "speiz_codec.h"
#include "speiz_reader.h"
#include "unity.h"

#define BLOCK_SIZE 256u
#define BLOCK_COUNT 4u
#define MAX_SAMPLES 300u
#define MINUTE 60u
#define HOUR 3600u
#define DAY 86400u

enum { TEMPERATURE = 1, HUMIDITY = 2, NOISE = 3, DOOR = 9 };

/* All samples that speiz has taken, in this order. */
typedef struct entry {
  uint64_t time;
  int32_t value;
  uint8_t series;
  bool saved; /* set by find_saved */
} entry_t;

static uint8_t chip[BLOCK_SIZE * BLOCK_COUNT];
static uint8_t memory[600];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_config_t config;
static speiz_t history;
static entry_t list[MAX_SAMPLES];
static uint32_t list_size;

static int (*ram_read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);

/* What speiz.h promises about every read. The fake flash itself checks the writes. */
static inline int checked_read(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(32, len);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(flash.block_size, off + len);
  return ram_read(ctx, block, off, buf, len);
}

static inline void new_chip(uint32_t block_size, uint16_t prog_size) {
  speiz_flash_ram_init(&ram, &flash, chip, block_size, sizeof chip / block_size, prog_size);
  ram.strict = true;
  ram_read = flash.read;
  flash.read = checked_read;
  config = (speiz_config_t){.flash = &flash, .memory = memory, .memory_size = sizeof memory};
  list_size = 0;
}

/* A series comes in order and without gaps. Only its oldest samples can be missing. */
static inline void mark_as_saved(uint32_t series, uint64_t time, int32_t value) {
  bool has_older = false;

  for (uint32_t i = 0; i < list_size; i++) {
    entry_t *entry = &list[i];
    if (entry->series != series) {
      continue;
    }
    if (entry->saved) {
      has_older = true;
    } else if (entry->time == time && entry->value == value) {
      entry->saved = true;
      return;
    } else {
      TEST_ASSERT_FALSE_MESSAGE(has_older, "a sample is missing");
    }
  }
  TEST_FAIL_MESSAGE("a sample was never added, or comes twice");
}

/* Compares everything that is saved with the list. */
static inline void find_saved(void) {
  speiz_reader_t reader;
  speiz_decoder_t decoder;
  uint64_t time;
  int32_t value;

  for (uint32_t i = 0; i < list_size; i++) {
    list[i].saved = false;
  }
  speiz_reader_init(&reader, &flash);
  while (speiz_reader_next(&reader) == 1) {
    speiz_decoder_init(&decoder, &flash, reader.place.block, &reader.chunk);
    while (speiz_decoder_next(&decoder, &time, &value) == 1) {
      mark_as_saved(reader.chunk.series, time, value);
    }
  }
}

static inline uint32_t count_saved(uint32_t series) {
  uint32_t count = 0;

  find_saved();
  for (uint32_t i = 0; i < list_size; i++) {
    count += list[i].saved && list[i].series == series;
  }
  return count;
}

static inline void expect_all_saved(void) {
  find_saved();
  for (uint32_t i = 0; i < list_size; i++) {
    TEST_ASSERT_TRUE(list[i].saved);
  }
}

/* What waited in memory before is lost, so it is removed from the list. */
static inline void open_history(void) {
  uint32_t saved = 0;

  TEST_ASSERT_EQUAL_INT(0, speiz_open(&history, &config));
  find_saved();
  for (uint32_t i = 0; i < list_size; i++) {
    if (list[i].saved) {
      list[saved++] = list[i];
    }
  }
  list_size = saved;
}

static inline int try_to_add(uint32_t series, uint64_t time, int32_t value) {
  int result = speiz_add(&history, series, time, value);
  if (result == 0) {
    TEST_ASSERT_LESS_THAN_UINT32(MAX_SAMPLES, list_size);
    list[list_size++] = (entry_t){.time = time, .value = value, .series = (uint8_t)series};
  }
  return result;
}

static inline void add(uint32_t series, uint64_t time, int32_t value) {
  TEST_ASSERT_EQUAL_INT(0, try_to_add(series, time, value));
}

static inline void save(void) { TEST_ASSERT_EQUAL_INT(0, speiz_save(&history)); }

/* A value that needs many bits. */
static inline int32_t noise(uint32_t i) { return (int32_t)((i + 1) * 0x9E3779B9u); }

#endif
