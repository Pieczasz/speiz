/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_codec.h"
#include "speiz_log.h"

#include <assert.h>
#include <string.h>

#define BLOCK_SIZE 128u
#define MAX_BLOCK_COUNT 4u
#define FIRST_TIME 12345u

static uint8_t memory[BLOCK_SIZE * MAX_BLOCK_COUNT];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_log_t log_;
static int (*ram_prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);

/* Replaces the real checksum, which the fuzzer could never guess. */
uint32_t speiz_crc32c(uint32_t crc, const void *data, size_t len) {
  (void)crc, (void)data, (void)len;
  return 0;
}

static int prog_only_erased_bytes(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                  uint32_t len) {
  for (uint32_t i = 0; i < len; i++) {
    assert(memory[block * BLOCK_SIZE + off + i] == 0xFF);
  }
  return ram_prog(ctx, block, off, buf, len);
}

static void decode(uint32_t block, const speiz_chunk_header_t *header) {
  uint8_t payload[BLOCK_SIZE];
  speiz_decoder_t decoder;
  uint64_t time;
  int32_t value;
  uint32_t samples = 0;

  assert(flash.read(flash.ctx, block, header->payload_off, payload, header->payload_size) == 0);
  speiz_decoder_init(&decoder, payload, header->payload_size, header->first_time);
  while (speiz_decoder_next(&decoder, &time, &value) == 1) {
    samples++;
  }
  assert(samples <= SPEIZ_CODEC_MAX_SAMPLES);
}

static speiz_chunk_header_t read_all(void) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  uint32_t chunks = 0;
  int found;

  while ((found = speiz_log_next(&log_, &cursor, &header)) == 1) {
    assert(++chunks < sizeof memory);
    decode(cursor.place.block, &header);
  }
  assert(found == 0);
  return cursor.last;
}

/* speiz never uses a number twice. If it still happens, only one of the blocks is read. */
static bool a_number_is_used_twice(void) {
  for (uint32_t i = 0; i < flash.block_count; i++) {
    for (uint32_t k = 0; k < i; k++) {
      if (memcmp(memory + i * BLOCK_SIZE + 8, memory + k * BLOCK_SIZE + 8, 4) == 0) {
        return true;
      }
    }
  }
  return false;
}

static void append_and_find_it(void) {
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + 1 + SPEIZ_BLOCK_HEADER_SIZE] = {0};
  speiz_chunk_header_t header = {.first_time = FIRST_TIME, .payload_size = 1, .series = 7};

  if (speiz_log_append(&log_, &header, chunk) == 0 && !a_number_is_used_twice()) {
    speiz_chunk_header_t newest = read_all();
    assert(newest.first_time == FIRST_TIME && newest.series == 7);
  }
}

/* Uses the bytes that are there as the fields of a valid header. */
static void make_header_valid(uint32_t block) {
  uint8_t *start = memory + block * BLOCK_SIZE;
  speiz_block_header_t header;
  memcpy(&header, start, sizeof header);
  header.block_seq >>= 1; /* higher numbers take longer than a chip lives */
  memset(start, 0xFF, SPEIZ_BLOCK_HEADER_SIZE);
  assert(speiz_block_header_write(&flash, block, &header) == 0);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static uint8_t before[sizeof memory];

  if (size < 2 || size - 2 > sizeof memory) {
    return -1;
  }
  uint16_t prog_size = (uint16_t)(1u << data[0] % 6);
  uint32_t block_count = 2u + data[0] / 6 % (MAX_BLOCK_COUNT - 1);
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, block_count, prog_size);
  ram_prog = flash.prog;
  flash.prog = prog_only_erased_bytes;

  memcpy(memory, data + 2, size - 2);
  for (uint32_t block = 0; block < block_count; block++) {
    if ((data[1] >> block & 1) != 0) {
      make_header_valid(block);
    }
  }
  memcpy(before, memory, sizeof memory);

  if (speiz_log_open(&log_, &flash, 0) == 0) {
    read_all();
    append_and_find_it();
  } else {
    assert(memcmp(memory, before, sizeof memory) == 0);
  }
  return 0;
}
