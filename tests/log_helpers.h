/* SPDX-License-Identifier: MIT */
/* A log on a small chip, and chunks whose content follows from their number. */
#ifndef LOG_HELPERS_H
#define LOG_HELPERS_H

#include "flash_ram.h"
#include "speiz_log.h"
#include "speiz_reader.h"
#include "unity.h"

#define BLOCK_SIZE 256u
#define BLOCK_COUNT 4u
#define MAX_BLOCK_COUNT 8u
#define MAX_PAYLOAD 60u
#define MAX_CHUNKS 64u

/* Everything that can be read, from the oldest chunk to the newest. */
typedef struct content {
  uint32_t chunks;
  uint32_t blocks;
  uint32_t number[MAX_CHUNKS];
  uint32_t boot[MAX_CHUNKS];
  uint32_t block[MAX_CHUNKS];
  uint32_t block_seq[MAX_CHUNKS];
  uint32_t off[MAX_CHUNKS];
} content_t;

static uint8_t memory[BLOCK_SIZE * MAX_BLOCK_COUNT];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_log_t log_;
static content_t before, after;

static int (*ram_prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);

/* Many chips report an error, or damage the data, if the same place is written twice. */
static inline int prog_only_if_erased(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                      uint32_t len) {
  if (off >= SPEIZ_BLOCK_HEADER_SIZE) {
    TEST_ASSERT_EACH_EQUAL_HEX8(0xFF, memory + block * flash.block_size + off, len);
  }
  return ram_prog(ctx, block, off, buf, len);
}

static inline void new_chip(uint32_t block_count, uint16_t prog_size) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, block_count, prog_size);
  ram.strict = true;
  ram_prog = flash.prog;
  flash.prog = prog_only_if_erased;
}

static inline void open_log(void) { TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log_, &flash)); }

static inline uint8_t series_of(uint32_t number) { return (uint8_t)(number % 3); }
static inline uint16_t payload_size_of(uint32_t number) {
  return (uint16_t)(1 + number * 13 % MAX_PAYLOAD);
}
static inline uint16_t samples_of(uint32_t number) { return (uint16_t)(1 + number % 256); }
static inline uint8_t payload_byte(uint32_t number, uint32_t i) {
  return (uint8_t)(number * 31 + i);
}

static inline speiz_chunk_header_t make_chunk(uint32_t number, uint8_t *payload) {
  for (uint32_t i = 0; i < payload_size_of(number); i++) {
    payload[i] = payload_byte(number, i);
  }
  return (speiz_chunk_header_t){.first_time = number,
                                .samples = samples_of(number),
                                .payload_size = payload_size_of(number),
                                .series = series_of(number)};
}

static inline int append(uint32_t number) {
  uint8_t payload[MAX_PAYLOAD];
  speiz_chunk_header_t header = make_chunk(number, payload);
  return speiz_log_append(&log_, &header, payload);
}

static inline void save(uint32_t number) { TEST_ASSERT_EQUAL_INT(0, append(number)); }

static inline void save_range(uint32_t first, uint32_t last) {
  for (uint32_t number = first; number <= last; number++) {
    save(number);
  }
}

static inline void save_in_new_block(uint32_t number) {
  log_.write_off = BLOCK_SIZE;
  save(number);
}

static inline void read_all(content_t *content) {
  speiz_reader_t reader;
  uint32_t count = 0;
  int found;

  speiz_reader_init(&reader, &flash);
  content->blocks = 0;
  while ((found = speiz_reader_next(&reader)) == 1) {
    uint8_t payload[MAX_PAYLOAD];
    uint32_t number = (uint32_t)reader.chunk.first_time;

    TEST_ASSERT_EQUAL_UINT8(series_of(number), reader.chunk.series);
    TEST_ASSERT_EQUAL_UINT16(samples_of(number), reader.chunk.samples);
    TEST_ASSERT_EQUAL_UINT16(payload_size_of(number), reader.chunk.payload_size);
    TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, reader.place.block, reader.chunk.payload_off,
                                        payload, reader.chunk.payload_size));
    for (uint32_t i = 0; i < reader.chunk.payload_size; i++) {
      TEST_ASSERT_EQUAL_HEX8(payload_byte(number, i), payload[i]);
    }

    TEST_ASSERT_LESS_THAN_UINT32(MAX_CHUNKS, count);
    content->number[count] = number;
    content->boot[count] = reader.chunk.boot_id;
    content->block[count] = reader.place.block;
    content->block_seq[count] = reader.place.block_header.block_seq;
    content->off[count] = reader.chunk.off;
    content->blocks += count == 0 || content->block[count] != content->block[count - 1];
    count++;
  }
  TEST_ASSERT_EQUAL_INT(0, found);
  TEST_ASSERT_EQUAL_INT(0, speiz_reader_next(&reader));
  content->chunks = count;
}

static inline uint32_t newest_chunk(void) {
  read_all(&after);
  TEST_ASSERT_GREATER_THAN_UINT32(0, after.chunks);
  return after.number[after.chunks - 1];
}

static inline void expect_chunks(const uint32_t *numbers, uint32_t count) {
  read_all(&after);
  TEST_ASSERT_EQUAL_UINT32(count, after.chunks);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(numbers, after.number, count);
}

/* EXPECT_CHUNKS(1, 3) fails unless exactly the chunks 1 and 3 can be read, in this order. */
#define EXPECT_CHUNKS(...)                                                                         \
  expect_chunks((const uint32_t[]){__VA_ARGS__},                                                   \
                sizeof((const uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

#endif
