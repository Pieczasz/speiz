/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_log.h"
#include "speiz_reader.h"

#include <assert.h>
#include <stddef.h>

#define BLOCK_SIZE 256u
#define MAX_BLOCK_COUNT 5u
#define MAX_PAYLOAD (BLOCK_SIZE - SPEIZ_BLOCK_HEADER_SIZE - SPEIZ_CHUNK_MAX_HEADER_SIZE)
#define MAX_CHUNKS 512u

typedef struct chunk {
  uint32_t block;
  uint16_t size;
  uint8_t series;
  bool saved;
  bool found;
  bool lost;
} chunk_t;

static uint8_t memory[BLOCK_SIZE * MAX_BLOCK_COUNT];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_log_t log_;
static chunk_t chunks[MAX_CHUNKS];
static uint32_t chunk_count;
static bool erasing_can_fail;
static uint32_t newest_end; /* behind the newest chunk that was saved */

static uint8_t payload_byte(uint32_t number, uint32_t i) { return (uint8_t)(number * 31 + i * 7); }
static uint16_t samples_of(uint32_t number) { return (uint16_t)(1 + number % 256); }

/* The upper half moves the clock far back and forth, the lower half tells the chunks apart. */
static uint64_t time_of(uint32_t number) {
  return (uint64_t)(number * 0x9E3779B9u >> number % 32) << 32 | number;
}

static void expect_right_content(uint32_t block, const speiz_chunk_header_t *header,
                                 uint32_t number) {
  const uint8_t *payload = memory + block * BLOCK_SIZE + header->payload_off;

  assert(number < chunk_count);
  assert(header->first_time == time_of(number));
  assert(header->samples == samples_of(number));
  assert(header->payload_size == chunks[number].size);
  assert(header->series == chunks[number].series);
  for (uint32_t i = 0; i < header->payload_size; i++) {
    assert(payload[i] == payload_byte(number, i));
  }
}

/* The oldest blocks go first, except that a block that cannot be erased keeps its chunks. */
static uint32_t count_lost_blocks(void) {
  uint32_t blocks = 0;
  bool older_one_is_there = false;

  for (uint32_t number = 0; number < chunk_count; number++) {
    if (!chunks[number].saved || chunks[number].lost) {
      continue;
    }
    if (chunks[number].found) {
      older_one_is_there = true;
    } else {
      assert(!older_one_is_there || erasing_can_fail);
      chunks[number].lost = true;
      blocks |= 1u << chunks[number].block;
    }
  }
  return (uint32_t)__builtin_popcount(blocks);
}

static void check(uint32_t blocks_may_be_lost) {
  speiz_reader_t reader;
  uint32_t next_number = 0;

  if (log_.error != 0) {
    return; /* it is closed and does not know everything, so speiz_read would not look either */
  }
  for (uint32_t number = 0; number < chunk_count; number++) {
    chunks[number].found = false;
  }
  int found = speiz_reader_start(&reader, &log_, 0, 0);
  while (found == 1 && (found = speiz_reader_next(&reader)) == 1) {
    uint32_t number = (uint32_t)reader.chunk.first_time;
    expect_right_content(reader.place.block, &reader.chunk, number);
    assert(number >= next_number && !chunks[number].lost);
    next_number = number + 1;
    chunks[number].found = true;
    chunks[number].block = reader.place.block;
  }
  assert(found == 0);
  assert(count_lost_blocks() <= blocks_may_be_lost);
  assert(next_number >= newest_end);
  newest_end = next_number;
}

static bool append(uint8_t size, uint8_t series) {
  uint8_t payload[MAX_PAYLOAD];
  uint32_t number = chunk_count++;
  uint16_t payload_size = (uint16_t)(1 + size % MAX_PAYLOAD);
  speiz_chunk_header_t header = {.first_time = time_of(number),
                                 .samples = samples_of(number),
                                 .payload_size = payload_size,
                                 .series = series};

  for (uint32_t i = 0; i < payload_size; i++) {
    payload[i] = payload_byte(number, i);
  }
  chunks[number] = (chunk_t){.size = payload_size, .series = series};
  chunks[number].saved = speiz_log_append(&log_, &header, payload) == 0;
  chunks[number].block = log_.current.block;
  if (chunks[number].saved) {
    newest_end = number + 1;
  }
  return chunks[number].saved;
}

static void restart(void) {
  speiz_flash_ram_power_on(&ram);
  if (speiz_log_open(&log_, &flash) != 0) {
    assert(speiz_log_open(&log_, &flash) == 0);
  }
}

static void step(uint8_t action, uint8_t number) {
  uint32_t blocks_may_be_lost = ram.broken_blocks != 0 ? SPEIZ_LOG_MAX_FAILED_BLOCKS : 1;
  bool can_fail = ram.broken_blocks != 0 || log_.failed_calls < log_.next_try;

  switch (action % 8) {
  case 0:
    speiz_flash_ram_tear_on_cut(&ram, action / 8);
    speiz_flash_ram_cut_power_after(&ram, number);
    break;
  case 1:
    restart();
    break;
  case 2:
    if (number < 128) {
      speiz_flash_ram_fail_read_after(&ram, number);
      restart();
    } else {
      speiz_flash_ram_fault_t fault = (speiz_flash_ram_fault_t)(action / 8 % 5);
      speiz_flash_ram_break_blocks(&ram, number % 32, fault);
      erasing_can_fail |= fault <= SPEIZ_FLASH_RAM_ERASE_DOES_NOTHING;
    }
    break;
  case 3:
    speiz_flash_ram_fail_read_after(&ram, action / 8);
    append(number, 0);
    blocks_may_be_lost = SPEIZ_LOG_MAX_FAILED_BLOCKS;
    break;
  default:
    assert(append(number, action / 8) || !ram.powered || can_fail);
  }
  ram.read_error_armed = false;
  if (!ram.powered) {
    restart();
  }
  check(blocks_may_be_lost);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0 || size / 2 > MAX_CHUNKS) {
    return -1;
  }
  uint16_t prog_size = (uint16_t)(1u << data[0] % 6);
  uint32_t block_count = 2u + data[0] / 6 % (MAX_BLOCK_COUNT - 1);
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, block_count, prog_size);
  ram.strict = true;
  chunk_count = 0;
  erasing_can_fail = false;
  newest_end = 0;

  restart();
  for (size_t i = 1; i + 1 < size; i += 2) {
    step(data[i], data[i + 1]);
  }
  return 0;
}
