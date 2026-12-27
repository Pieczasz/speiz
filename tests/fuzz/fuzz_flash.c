/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_block.h"

#include <assert.h>
#include <string.h>

#define BLOCK_SIZE 128u
#define MAX_BLOCK_COUNT 4u
#define SETTINGS_SIZE 5u

static uint8_t chip[BLOCK_SIZE * MAX_BLOCK_COUNT];
static uint8_t memory[100];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_t history;
static int (*ram_prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);

/* Replaces the real checksum, which the fuzzer could never guess. */
uint32_t speiz_crc32c(uint32_t crc, const void *data, size_t len) {
  (void)crc, (void)data, (void)len;
  return 0;
}

static int prog_only_erased_bytes(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                  uint32_t len) {
  for (uint32_t i = 0; i < len; i++) {
    assert(chip[block * BLOCK_SIZE + off + i] == 0xFF);
  }
  return ram_prog(ctx, block, off, buf, len);
}

/* Returns the last sample. */
static speiz_sample_t read_all(void) {
  speiz_sample_t samples[32];
  speiz_sample_t last = {0};
  int count;

  while ((count = speiz_read(&history, last.id, samples, 32)) > 0) {
    for (int i = 0; i < count; i++) {
      assert(samples[i].id > last.id);
      last = samples[i];
    }
  }
  assert(count == 0);
  return last;
}

/* speiz never uses a number twice. If it still happens, only one of the blocks is read. */
static bool a_number_is_used_twice(void) {
  for (uint32_t i = 0; i < flash.block_count; i++) {
    for (uint32_t k = 0; k < i; k++) {
      if (memcmp(chip + i * BLOCK_SIZE + 8, chip + k * BLOCK_SIZE + 8, 4) == 0) {
        return true;
      }
    }
  }
  return false;
}

static void add_and_find(uint32_t series, uint64_t time, int32_t value) {
  assert(speiz_add(&history, series, time, value) == 0);
  if (speiz_save(&history) == 0 && !a_number_is_used_twice()) {
    speiz_sample_t last = read_all();
    assert(last.series == series && last.time == time && last.value == value);
  }
}

/* Uses the bytes that are there as the fields of a valid header. */
static void make_header_valid(uint32_t block) {
  uint8_t *start = chip + block * BLOCK_SIZE;
  speiz_block_header_t header;
  memcpy(&header, start, sizeof header);
  header.block_seq >>= 1; /* higher numbers take longer than a chip lives */
  memset(start, 0xFF, SPEIZ_BLOCK_HEADER_SIZE);
  assert(speiz_block_header_write(&flash, block, &header) == 0);
}

/* The input: flash settings, which headers are valid, the 3 parts of an id, bytes on the flash. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static uint8_t before[sizeof chip];
  const speiz_config_t config = {
      .flash = &flash, .memory = memory, .memory_size = sizeof memory, .save_after_samples = 1};
  speiz_sample_t sample;

  if (size < SETTINGS_SIZE || size - SETTINGS_SIZE > sizeof chip) {
    return -1;
  }
  uint16_t prog_size = (uint16_t)(1u << data[0] % 6);
  uint32_t block_count = 2u + data[0] / 6 % (MAX_BLOCK_COUNT - 1);
  speiz_flash_ram_init(&ram, &flash, chip, BLOCK_SIZE, block_count, prog_size);
  ram_prog = flash.prog;
  flash.prog = prog_only_erased_bytes;

  memcpy(chip, data + SETTINGS_SIZE, size - SETTINGS_SIZE);
  for (uint32_t block = 0; block < block_count; block++) {
    if ((data[1] >> block & 1) != 0) {
      make_header_valid(block);
    }
  }
  memcpy(before, chip, sizeof chip);

  if (speiz_open(&history, &config) == 0) {
    read_all();
    uint64_t any_id = (uint64_t)data[2] << 32 | (uint64_t)data[3] << 8 | data[4];
    assert(speiz_read(&history, any_id, &sample, 1) >= 0);
    add_and_find(7, 12345, -1);
  } else {
    assert(memcmp(chip, before, sizeof chip) == 0);
  }
  return 0;
}
