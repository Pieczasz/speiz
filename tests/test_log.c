/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_log.h"
#include "unity.h"

#include <string.h>

#define BLOCK_SIZE 256u
#define BLOCK_COUNT 4u
#define MAX_BLOCK_COUNT 8u
#define MAX_PAYLOAD 60u
#define MAX_CHUNKS 64u

static uint8_t memory[BLOCK_SIZE * MAX_BLOCK_COUNT];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_log_t log_;

static uint32_t numbers_before[MAX_CHUNKS], numbers_after[MAX_CHUNKS];

static void new_chip(uint16_t prog_size) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, prog_size);
  ram.strict = true;
}

void setUp(void) { new_chip(4); }
void tearDown(void) {}

static uint8_t series_of(uint32_t number) { return (uint8_t)(number % 3); }
static uint16_t payload_size_of(uint32_t number) {
  return (uint16_t)(1 + number * 13 % MAX_PAYLOAD);
}
static uint8_t payload_byte(uint32_t number, uint32_t i) { return (uint8_t)(number * 31 + i); }

static speiz_chunk_header_t make_chunk(uint32_t number, uint8_t *chunk) {
  for (uint32_t i = 0; i < payload_size_of(number); i++) {
    chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + i] = payload_byte(number, i);
  }
  return (speiz_chunk_header_t){
      .first_time = number, .payload_size = payload_size_of(number), .series = series_of(number)};
}

static int append(uint32_t number) {
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + MAX_PAYLOAD + 32];
  speiz_chunk_header_t header = make_chunk(number, chunk);
  return speiz_log_append(&log_, &header, chunk);
}

static void open_log(void) { TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log_, &flash, 0)); }

static void append_ok(uint32_t from, uint32_t count) {
  for (uint32_t number = from; number < from + count; number++) {
    TEST_ASSERT_EQUAL_INT(0, append(number));
  }
}

static uint32_t read_all(uint32_t *numbers) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  uint32_t count = 0;
  int result;

  while ((result = speiz_log_next(&log_, &cursor, &header)) == 1) {
    uint8_t payload[MAX_PAYLOAD];
    uint32_t number = (uint32_t)header.first_time;

    TEST_ASSERT_EQUAL_UINT8(series_of(number), header.series);
    TEST_ASSERT_EQUAL_UINT16(payload_size_of(number), header.payload_size);
    TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, cursor.place.block, header.payload_off, payload,
                                        header.payload_size));
    for (uint32_t i = 0; i < header.payload_size; i++) {
      TEST_ASSERT_EQUAL_HEX8(payload_byte(number, i), payload[i]);
    }

    TEST_ASSERT_LESS_THAN_UINT32(MAX_CHUNKS, count);
    numbers[count++] = number;
  }
  TEST_ASSERT_EQUAL_INT(0, result);
  TEST_ASSERT_EQUAL_INT(0, speiz_log_next(&log_, &cursor, &header));
  return count;
}

static uint32_t boots_of_all_chunks(uint32_t *boots) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  uint32_t count = 0;
  while (speiz_log_next(&log_, &cursor, &header) == 1) {
    boots[count++] = header.boot_id;
  }
  return count;
}

static speiz_log_cursor_t find_chunk(uint32_t number) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  do {
    TEST_ASSERT_EQUAL_INT(1, speiz_log_next(&log_, &cursor, &header));
  } while (header.first_time != number);
  return cursor;
}

static uint8_t *payload_on_flash(uint32_t number) {
  speiz_log_cursor_t cursor = find_chunk(number);
  return memory + cursor.place.block * BLOCK_SIZE + cursor.last.payload_off;
}

static uint32_t chunks_in_block(uint32_t block) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  uint32_t count = 0;
  while (speiz_log_next(&log_, &cursor, &header) == 1) {
    count += cursor.place.block == block;
  }
  return count;
}

static uint32_t chunks_in_oldest_blocks(uint32_t blocks) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  uint32_t block = UINT32_MAX;
  uint32_t count = 0;
  while (speiz_log_next(&log_, &cursor, &header) == 1) {
    if (cursor.place.block != block && blocks-- == 0) {
      break;
    }
    block = cursor.place.block;
    count++;
  }
  return count;
}

static void test_new_chip_is_empty(void) {
  open_log();
  TEST_ASSERT_EQUAL_UINT32(0, read_all(numbers_after));
  TEST_ASSERT_EQUAL_UINT32(1, log_.boot_id);
}

static void expect_flash_is_refused(uint32_t block_size, uint32_t block_count, uint16_t prog_size) {
  speiz_flash_t bad = flash;
  bad.block_size = block_size;
  bad.block_count = block_count;
  bad.prog_size = prog_size;
  TEST_ASSERT_EQUAL_INT(-1, speiz_log_open(&log_, &bad, 0));
}

static void test_unusable_flash_settings_are_refused(void) {
  expect_flash_is_refused(BLOCK_SIZE, 0, 4);
  expect_flash_is_refused(BLOCK_SIZE, 1, 4);
  expect_flash_is_refused(BLOCK_SIZE, BLOCK_COUNT, 0);
  expect_flash_is_refused(BLOCK_SIZE, BLOCK_COUNT, 3);
  expect_flash_is_refused(BLOCK_SIZE, BLOCK_COUNT, 64);
  expect_flash_is_refused(SPEIZ_MIN_BLOCK_SIZE / 2, BLOCK_COUNT, 4);
  expect_flash_is_refused(BLOCK_SIZE - SPEIZ_BLOCK_HEADER_SIZE, BLOCK_COUNT, 4);
}

static void test_smallest_flash_settings_work(void) {
  speiz_flash_ram_init(&ram, &flash, memory, SPEIZ_MIN_BLOCK_SIZE, 2, 1);
  open_log();
  append_ok(1, 20);
  TEST_ASSERT_EQUAL_UINT32(20, numbers_after[read_all(numbers_after) - 1]);
}

static void test_several_series_come_back_in_order(void) {
  open_log();
  append_ok(1, 9);
  TEST_ASSERT_EQUAL_UINT32(9, read_all(numbers_after));
  for (uint32_t i = 0; i < 9; i++) {
    TEST_ASSERT_EQUAL_UINT32(i + 1, numbers_after[i]);
  }
}

static void test_full_ring_keeps_the_newest_chunks(void) {
  for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
    new_chip(prog_size);
    open_log();
    for (uint32_t number = 1; number <= 100; number++) {
      TEST_ASSERT_EQUAL_INT(0, append(number));
      uint32_t count = read_all(numbers_after);
      TEST_ASSERT_GREATER_OR_EQUAL_UINT32(number < 6 ? number : 6, count);
      for (uint32_t i = 0; i < count; i++) {
        TEST_ASSERT_EQUAL_UINT32(number - count + 1 + i, numbers_after[i]);
      }
    }
  }
}

static void test_every_chunk_is_one_flash_write(void) {
  open_log();
  append_ok(1, 40);
  TEST_ASSERT_EQUAL_UINT32(40 + ram.erase_calls, ram.prog_calls);
}

static void test_chunk_sizes_that_cannot_be_stored_are_refused(void) {
  static uint8_t chunk[BLOCK_SIZE];
  const uint16_t largest = BLOCK_SIZE - SPEIZ_BLOCK_HEADER_SIZE - SPEIZ_CHUNK_MAX_HEADER_SIZE;
  speiz_chunk_header_t header = {.payload_size = largest};
  open_log();
  TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log_, &header, chunk));
  uint32_t erase_calls = ram.erase_calls;
  header.payload_size = (uint16_t)(largest + 1);
  TEST_ASSERT_EQUAL_INT(-1, speiz_log_append(&log_, &header, chunk));
  header.payload_size = 0;
  TEST_ASSERT_EQUAL_INT(-1, speiz_log_append(&log_, &header, chunk));
  header.payload_size = 0xFFFF;
  TEST_ASSERT_EQUAL_INT(-1, speiz_log_append(&log_, &header, chunk));
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
}

static void test_series_that_cannot_be_stored_are_refused(void) {
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + 4] = {0};
  speiz_chunk_header_t header = {.payload_size = 1, .series = SPEIZ_CHUNK_MAX_SERIES};
  open_log();
  TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log_, &header, chunk));
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  TEST_ASSERT_EQUAL_INT(1, speiz_log_next(&log_, &cursor, &header));
  TEST_ASSERT_EQUAL_UINT8(SPEIZ_CHUNK_MAX_SERIES, header.series);

  header.series = SPEIZ_CHUNK_MAX_SERIES + 1;
  TEST_ASSERT_EQUAL_INT(-1, speiz_log_append(&log_, &header, chunk));
  TEST_ASSERT_EQUAL_UINT32(1, ram.erase_calls);
}

static int append_at(uint64_t time) {
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + 4] = {0};
  speiz_chunk_header_t header = {.first_time = time, .payload_size = 1};
  return speiz_log_append(&log_, &header, chunk);
}

static void test_every_time_comes_back_exactly(void) {
  const uint64_t times[] = {0, 1, 1000, INT64_MAX, (uint64_t)INT64_MAX + 1, UINT64_MAX};
  const uint32_t count = sizeof times / sizeof times[0];
  speiz_chunk_header_t header;

  for (uint32_t block_start = 0; block_start < count; block_start++) {
    setUp();
    open_log();
    TEST_ASSERT_EQUAL_INT(0, append_at(times[block_start]));
    for (uint32_t i = 0; i < count; i++) {
      TEST_ASSERT_EQUAL_INT(0, append_at(times[i]));
    }

    speiz_log_cursor_t cursor = speiz_log_begin(&log_);
    TEST_ASSERT_EQUAL_INT(1, speiz_log_next(&log_, &cursor, &header));
    TEST_ASSERT_EQUAL_HEX64(times[block_start], header.first_time);
    for (uint32_t i = 0; i < count; i++) {
      TEST_ASSERT_EQUAL_INT(1, speiz_log_next(&log_, &cursor, &header));
      TEST_ASSERT_EQUAL_HEX64(times[i], header.first_time);
    }
    TEST_ASSERT_EQUAL_UINT32(1, ram.erase_calls);
  }
}

static void test_block_header_tells_when_the_block_was_started(void) {
  speiz_block_header_t header;
  TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log_, &flash, 0xCAFE));
  TEST_ASSERT_EQUAL_INT(0, append_at(0x1122334455));
  TEST_ASSERT_EQUAL_INT(0, append_at(0x1122334466));
  TEST_ASSERT_EQUAL_INT(1, speiz_block_header_read(&flash, 0, &header));
  TEST_ASSERT_EQUAL_UINT32(1, header.block_seq);
  TEST_ASSERT_EQUAL_UINT32(1, header.boot_id);
  TEST_ASSERT_EQUAL_HEX64(0x1122334455, header.first_time);
  TEST_ASSERT_EQUAL_HEX32(0xCAFE, header.schema_hash);
}

static void test_padding_on_flash_stays_erased(void) {
  new_chip(8);
  open_log();
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + 2 + 7] = {0};
  speiz_chunk_header_t header = {.payload_size = 2};
  TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log_, &header, chunk));
  TEST_ASSERT_EQUAL_UINT32(SPEIZ_BLOCK_HEADER_SIZE + 16, log_.write_off);
  TEST_ASSERT_EACH_EQUAL_HEX8(0xFF, payload_on_flash(0) + 2, 7);
}

static void test_chunks_fill_a_block_to_the_last_byte(void) {
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + 25 + 3] = {0};
  speiz_chunk_header_t header = {.payload_size = 25}; /* 32 bytes with the header */

  open_log();
  for (uint32_t i = 0; i < (BLOCK_SIZE - SPEIZ_BLOCK_HEADER_SIZE) / 32; i++) {
    TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log_, &header, chunk));
  }
  TEST_ASSERT_EQUAL_UINT32(BLOCK_SIZE, log_.write_off);
  TEST_ASSERT_EQUAL_UINT32(1, ram.erase_calls);
}

static void test_damaged_payload_loses_only_that_chunk(void) {
  open_log();
  append_ok(1, 3);
  *payload_on_flash(2) ^= 0x01;
  TEST_ASSERT_EQUAL_UINT32(2, read_all(numbers_after));
  TEST_ASSERT_EQUAL_UINT32(1, numbers_after[0]);
  TEST_ASSERT_EQUAL_UINT32(3, numbers_after[1]);
}

static void test_damaged_chunk_header_loses_only_that_chunk(void) {
  open_log();
  append_ok(1, 5);
  uint8_t *header = payload_on_flash(2) - 7;
  for (uint32_t bit = 0; bit < 7 * 8; bit++) {
    header[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    TEST_ASSERT_EQUAL_UINT32(4, read_all(numbers_after));
    TEST_ASSERT_EQUAL_UINT32(1, numbers_after[0]);
    TEST_ASSERT_EQUAL_UINT32(3, numbers_after[1]);
    header[bit / 8] ^= (uint8_t)(1u << (bit % 8));
  }
}

static void test_damaged_block_header_loses_only_that_block(void) {
  open_log();
  append_ok(1, 20);
  uint32_t count = read_all(numbers_before);
  uint32_t damaged = find_chunk(numbers_before[count / 2]).place.block;
  uint32_t lost = chunks_in_block(damaged);
  TEST_ASSERT_GREATER_THAN_UINT32(0, lost);

  memory[damaged * BLOCK_SIZE] ^= 0x01;
  open_log();
  TEST_ASSERT_EQUAL_UINT32(count - lost, read_all(numbers_after));
}

static void test_damaged_blocks_are_used_again(void) {
  for (uint32_t damaged = 0; damaged < 1u << BLOCK_COUNT; damaged++) {
    setUp();
    open_log();
    append_ok(1, 20);
    for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
      memory[block * BLOCK_SIZE] ^= (uint8_t)(damaged >> block & 1);
    }
    open_log();
    append_ok(21, 40);
    for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
      TEST_ASSERT_GREATER_THAN_UINT32(0, chunks_in_block(block));
    }
  }
}

static void cut_power_during_append(uint32_t filled, uint16_t prog_size, bool reopen) {
  for (uint32_t cut = 0;; cut++) {
    new_chip(prog_size);
    open_log();
    append_ok(1, filled);
    uint32_t before = read_all(numbers_before);
    uint32_t in_oldest_block = chunks_in_oldest_blocks(1);
    bool ring_is_full = chunks_in_oldest_blocks(BLOCK_COUNT - 1) < before;

    uint32_t erase_calls = ram.erase_calls;
    speiz_flash_ram_cut_power_after(&ram, cut);
    int result = append(filled + 1);
    uint32_t lost = ring_is_full && ram.erase_calls > erase_calls ? in_oldest_block : 0;
    speiz_flash_ram_power_on(&ram);
    if (result == 0) {
      return;
    }

    if (reopen) {
      open_log();
    }
    uint32_t after = read_all(numbers_after);
    TEST_ASSERT_EQUAL_UINT32(before - lost, after);
    TEST_ASSERT_EQUAL_UINT32_ARRAY(numbers_before + lost, numbers_after, after ? after : 1);

    TEST_ASSERT_EQUAL_INT(0, append(filled + 1));
    after = read_all(numbers_after);
    TEST_ASSERT_EQUAL_UINT32(filled + 1, numbers_after[after - 1]);
  }
}

static void test_power_cut_at_every_step_loses_no_saved_chunk(void) {
  for (uint32_t filled = 1; filled <= 30; filled++) {
    cut_power_during_append(filled, 8, true);
    cut_power_during_append(filled, 8, false);
  }
  cut_power_during_append(3, 1, true);
  cut_power_during_append(17, 1, true);
}

static int (*ram_prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);
static uint32_t units_until_cut;

static int cut_power_during_a_chunk(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                    uint32_t len) {
  if (off >= SPEIZ_BLOCK_HEADER_SIZE) {
    speiz_flash_ram_cut_power_after(&ram, units_until_cut);
  }
  return ram_prog(ctx, block, off, buf, len);
}

static void expect_only_the_oldest_blocks_are_lost(uint32_t before, uint32_t may_be_lost) {
  uint32_t after = read_all(numbers_after);
  TEST_ASSERT_GREATER_THAN_UINT32(0, after);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(before - may_be_lost, after);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(numbers_before + before - after, numbers_after, after);
}

static void cut_power_during_every_save(uint32_t block_count, uint32_t filled) {
  const uint32_t large_chunk = 55;

  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, block_count, 8);
  open_log();
  append_ok(1, filled);
  uint32_t before = read_all(numbers_before);
  uint32_t in_oldest_block = chunks_in_oldest_blocks(1);

  ram_prog = flash.prog;
  flash.prog = cut_power_during_a_chunk;
  for (uint32_t i = 0; i < 30; i++) {
    TEST_ASSERT_EQUAL_INT(-1, append(large_chunk));
    speiz_flash_ram_power_on(&ram);
    open_log();
  }
  flash.prog = ram_prog;

  expect_only_the_oldest_blocks_are_lost(before, in_oldest_block);
  append_ok(large_chunk, 1);
  TEST_ASSERT_EQUAL_UINT32(large_chunk, numbers_after[read_all(numbers_after) - 1]);
}

static void test_power_cut_during_every_save_keeps_the_history(void) {
  for (uint32_t block_count = 2; block_count <= MAX_BLOCK_COUNT; block_count += 3) {
    for (uint32_t filled = 41; filled <= 50; filled += 3) {
      for (units_until_cut = 0; units_until_cut < 8; units_until_cut++) {
        cut_power_during_every_save(block_count, filled);
      }
    }
  }
}

static uint8_t first_byte_on_flash(uint32_t number) {
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + MAX_PAYLOAD];
  const speiz_block_header_t *block_header = &log_.newest.block_header;
  speiz_chunk_header_t header = make_chunk(number, chunk);
  header.boot_id = log_.boot_id;
  return *speiz_chunk_put_header(chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE, &header, block_header);
}

/* Only the last byte of the first chunk is missing, and the second one happens to start with it. So
 * the first chunk becomes valid after all, and it covers the start of the second one. */
static void test_chunk_that_completes_the_one_before_it_is_not_lost(void) {
  const uint32_t first = 25;
  const uint8_t missing_byte = payload_byte(first, 25);

  for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
    new_chip(prog_size);
    open_log();
    append_ok(first, 1);
    uint32_t size = log_.write_off - SPEIZ_BLOCK_HEADER_SIZE;
    TEST_ASSERT_EQUAL_UINT32(speiz_chunk_size_on_flash(&flash, 33), size);

    new_chip(prog_size);
    open_log();
    speiz_flash_ram_cut_power_after(&ram, 1 + (SPEIZ_BLOCK_HEADER_SIZE + 32) / prog_size);
    TEST_ASSERT_EQUAL_INT(-1, append(first));
    speiz_flash_ram_power_on(&ram);
    open_log();
    TEST_ASSERT_EQUAL_UINT32(0, read_all(numbers_after));

    uint32_t second = first + 1;
    while (first_byte_on_flash(second) != missing_byte || payload_size_of(second) > 20) {
      second++;
    }
    append_ok(second, 1);
    TEST_ASSERT_EQUAL_UINT32(2, read_all(numbers_after));
    TEST_ASSERT_EQUAL_UINT32(first, numbers_after[0]);
    TEST_ASSERT_EQUAL_UINT32(second, numbers_after[1]);
  }
}

static void test_read_error_is_reported(void) {
  open_log();
  append_ok(1, 1);
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  ram.powered = false;
  TEST_ASSERT_EQUAL_INT(-1, speiz_log_next(&log_, &cursor, &header));
  TEST_ASSERT_EQUAL_INT(-1, speiz_log_open(&log_, &flash, 0));
}

static void test_reading_continues_after_a_read_error(void) {
  open_log();
  append_ok(1, 12);
  uint32_t expected = read_all(numbers_before);
  uint32_t errors = 0;

  for (uint32_t failing = 0;; failing++) {
    speiz_log_cursor_t cursor = speiz_log_begin(&log_);
    speiz_chunk_header_t header;
    uint32_t count = 0;
    bool failed = false;
    int result;

    speiz_flash_ram_fail_read_after(&ram, failing);
    while ((result = speiz_log_next(&log_, &cursor, &header)) != 0) {
      if (result == -1) {
        failed = true;
        continue;
      }
      TEST_ASSERT_EQUAL_UINT32(numbers_before[count], (uint32_t)header.first_time);
      count++;
    }
    TEST_ASSERT_EQUAL_UINT32(expected, count);
    if (!failed) {
      break;
    }
    errors++;
  }
  TEST_ASSERT_GREATER_THAN_UINT32(expected, errors);
}

static const speiz_flash_ram_fault_t FAULTS[] = {
    SPEIZ_FLASH_RAM_ERASE_FAILS,
    SPEIZ_FLASH_RAM_ERASE_DOES_NOTHING,
    SPEIZ_FLASH_RAM_PROG_FAILS,
    SPEIZ_FLASH_RAM_PROG_STORES_A_WRONG_BIT,
    SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START,
};
#define FAULT_COUNT (sizeof FAULTS / sizeof FAULTS[0])

static void expect_newest_chunks_are_readable(uint32_t newest) {
  uint32_t count = read_all(numbers_after);
  uint32_t in_a_row = 1;

  TEST_ASSERT_GREATER_THAN_UINT32(0, count);
  TEST_ASSERT_EQUAL_UINT32(newest, numbers_after[count - 1]);
  for (uint32_t i = 1; i < count; i++) {
    TEST_ASSERT_GREATER_THAN_UINT32(numbers_after[i - 1], numbers_after[i]);
    in_a_row = numbers_after[i] == numbers_after[i - 1] + 1 ? in_a_row + 1 : 1;
  }
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(newest < 4 ? newest : 4, in_a_row);
}

/* Many chips report an error, or damage the data, if the same place is written twice. */
static int expect_erased_place_for_chunks(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                          uint32_t len) {
  if (off >= SPEIZ_BLOCK_HEADER_SIZE) {
    TEST_ASSERT_EACH_EQUAL_HEX8(0xFF, memory + block * BLOCK_SIZE + off, len);
  }
  return ram_prog(ctx, block, off, buf, len);
}

static void save_with_broken_blocks(speiz_flash_ram_fault_t fault, uint32_t broken_blocks,
                                    uint32_t filled, bool strict) {
  new_chip(8);
  ram.strict = strict;
  ram_prog = flash.prog;
  flash.prog = expect_erased_place_for_chunks;
  open_log();
  append_ok(1, filled);
  speiz_flash_ram_break_blocks(&ram, broken_blocks, fault);

  for (uint32_t number = filled + 1; number <= filled + 60; number++) {
    TEST_ASSERT_EQUAL_INT(0, append(number));
    expect_newest_chunks_are_readable(number);
    if (number % 7 == 0) {
      open_log();
      expect_newest_chunks_are_readable(number);
    }
  }
}

static void test_two_good_blocks_are_enough_to_keep_saving(void) {
  for (uint32_t i = 0; i < FAULT_COUNT; i++) {
    for (uint32_t one = 0; one < BLOCK_COUNT; one++) {
      for (uint32_t other = one; other < BLOCK_COUNT; other++) {
        uint32_t broken_blocks = 1u << one | 1u << other;
        save_with_broken_blocks(FAULTS[i], broken_blocks, 0, true);
        save_with_broken_blocks(FAULTS[i], broken_blocks, 17, true);
        save_with_broken_blocks(FAULTS[i], broken_blocks, 17, false);
      }
    }
  }
}

static void cut_power_during_first_chunk_of_a_block(uint32_t number, uint32_t units) {
  speiz_flash_ram_cut_power_after(&ram, 1 + SPEIZ_BLOCK_HEADER_SIZE / 4 + units);
  TEST_ASSERT_EQUAL_INT(-1, append(number));
  speiz_flash_ram_power_on(&ram);
  open_log();
}

static void test_chunk_after_a_read_error_in_a_new_header_is_not_lost(void) {
  const uint32_t large = 23;
  const uint32_t small = 24;
  uint32_t number = 1;
  open_log();
  do {
    append_ok(number++, 1);
  } while (BLOCK_SIZE - log_.write_off >= 68);

  cut_power_during_first_chunk_of_a_block(large, 15);
  for (uint32_t i = 0; i < 2; i++) {
    speiz_flash_ram_cut_power_after(&ram, 15);
    TEST_ASSERT_EQUAL_INT(-1, append(large));
    speiz_flash_ram_power_on(&ram);
    open_log();
  }

  speiz_flash_ram_fail_read_after(&ram, 1);
  TEST_ASSERT_EQUAL_INT(-1, append(large));
  append_ok(small, 1);
  append_ok(large, 1);
  uint32_t count = read_all(numbers_after);
  TEST_ASSERT_EQUAL_UINT32(number + 1, count);
  TEST_ASSERT_EQUAL_UINT32(small, numbers_after[count - 2]);
  TEST_ASSERT_EQUAL_UINT32(large, numbers_after[count - 1]);
}

static void test_restart_between_two_broken_blocks_does_not_stop_saving(void) {
  uint32_t number = 1;
  open_log();
  do {
    append_ok(number++, 1);
  } while (BLOCK_SIZE - log_.write_off >= 68);

  speiz_flash_ram_break_blocks(&ram, 1u << 1 | 1u << 2,
                               SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START);
  const uint32_t block_start = 1 + SPEIZ_BLOCK_HEADER_SIZE / 4;
  speiz_flash_ram_cut_power_after(&ram, 2 * block_start);
  TEST_ASSERT_EQUAL_INT(-1, append(23));
  speiz_flash_ram_power_on(&ram);
  open_log();
  TEST_ASSERT_EQUAL_UINT32(2, log_.newest.block);
  append_ok(23, 20);
}

static void test_every_opening_allows_the_same_number_of_failed_blocks(void) {
  speiz_flash_ram_break_blocks(&ram, 0xF, SPEIZ_FLASH_RAM_PROG_FAILS);
  for (uint32_t i = 1; i <= 3; i++) {
    open_log();
    TEST_ASSERT_EQUAL_INT(-1, append(1));
    TEST_ASSERT_EQUAL_INT(-1, append(1));
    TEST_ASSERT_EQUAL_UINT32(i * SPEIZ_LOG_MAX_FAILED_BLOCKS, ram.erase_calls);
  }
}

static int ignore_erase(void *ctx, uint32_t block) {
  (void)ctx;
  (void)block;
  return 0;
}

static int ignore_prog(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  (void)ctx;
  (void)block;
  (void)off;
  (void)buf;
  (void)len;
  return 0;
}

static void test_write_protected_flash_is_noticed(void) {
  open_log();
  append_ok(1, 20);
  uint32_t expected = read_all(numbers_before);
  flash.erase = ignore_erase;
  flash.prog = ignore_prog;
  TEST_ASSERT_EQUAL_INT(-1, append(21));
  TEST_ASSERT_EQUAL_UINT32(expected, read_all(numbers_after));
}

static void test_broken_connection_does_not_erase_the_history(void) {
  open_log();
  append_ok(1, 20);
  uint32_t erase_calls = ram.erase_calls;

  speiz_flash_ram_break_blocks(&ram, 0xF, SPEIZ_FLASH_RAM_PROG_FAILS);
  TEST_ASSERT_EQUAL_INT(-1, append(21));
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(erase_calls + SPEIZ_LOG_MAX_FAILED_BLOCKS, ram.erase_calls);
  erase_calls = ram.erase_calls;
  for (uint32_t i = 0; i < 50; i++) {
    TEST_ASSERT_EQUAL_INT(-1, append(21));
  }
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
  TEST_ASSERT_GREATER_THAN_UINT32(0, read_all(numbers_after));

  speiz_flash_ram_break_blocks(&ram, 0, SPEIZ_FLASH_RAM_PROG_FAILS);
  TEST_ASSERT_EQUAL_INT(-1, append(21));
  open_log();
  TEST_ASSERT_EQUAL_INT(0, append(21));
  uint32_t count = read_all(numbers_after);
  TEST_ASSERT_EQUAL_UINT32(21, numbers_after[count - 1]);
}

static void test_failing_writes_never_erase_the_newest_block(void) {
  for (uint32_t block_count = 2; block_count <= BLOCK_COUNT; block_count++) {
    for (uint32_t filled = 1; filled <= 30; filled++) {
      speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, block_count, 4);
      open_log();
      append_ok(1, filled);
      uint32_t newest_block = log_.newest.block;

      speiz_flash_ram_break_blocks(&ram, ~(1u << newest_block), SPEIZ_FLASH_RAM_PROG_FAILS);
      uint32_t number = filled + 1;
      while (append(number) == 0) {
        number++;
        TEST_ASSERT_LESS_THAN_UINT32(filled + 20, number);
      }
      TEST_ASSERT_EQUAL_UINT32(number - 1, numbers_after[read_all(numbers_after) - 1]);

      speiz_flash_ram_break_blocks(&ram, 0, SPEIZ_FLASH_RAM_PROG_FAILS);
      open_log();
      append_ok(number, 1);
      TEST_ASSERT_EQUAL_UINT32(number - 1, numbers_after[read_all(numbers_after) - 2]);
    }
  }
}

static void test_failing_chunk_writes_keep_the_history(void) {
  for (uint32_t block_count = 2; block_count <= MAX_BLOCK_COUNT; block_count++) {
    for (uint32_t filled = 1; filled <= 50; filled++) {
      speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, block_count, 4);
      open_log();
      append_ok(1, filled);
      uint32_t before = read_all(numbers_before);
      uint32_t may_be_lost = chunks_in_oldest_blocks(SPEIZ_LOG_MAX_FAILED_BLOCKS);

      speiz_flash_ram_break_blocks(&ram, UINT32_MAX, SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START);
      for (uint32_t i = 0; i < 5; i++) {
        TEST_ASSERT_EQUAL_INT(-1, append(filled + 1));
        expect_only_the_oldest_blocks_are_lost(before, may_be_lost);
        open_log();
        expect_only_the_oldest_blocks_are_lost(before, may_be_lost);
      }

      speiz_flash_ram_break_blocks(&ram, 0, SPEIZ_FLASH_RAM_PROG_FAILS);
      append_ok(filled + 1, 1);
      TEST_ASSERT_EQUAL_UINT32(filled, numbers_after[read_all(numbers_after) - 2]);
    }
  }
}

static void test_one_read_error_during_append_does_not_stop_saving(void) {
  for (uint32_t block_count = 2; block_count <= BLOCK_COUNT; block_count++) {
    for (uint32_t filled = 1; filled <= 20; filled++) {
      for (uint32_t failing = 0;; failing++) {
        speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, block_count, 4);
        open_log();
        append_ok(1, filled);

        speiz_flash_ram_fail_read_after(&ram, failing);
        int result = append(filled + 1);
        if (ram.read_error_armed) {
          break;
        }
        uint32_t newest = result == 0 ? filled + 1 : filled;
        TEST_ASSERT_EQUAL_UINT32(newest, numbers_after[read_all(numbers_after) - 1]);

        append_ok(newest + 1, 1);
        uint32_t count = read_all(numbers_after);
        TEST_ASSERT_EQUAL_UINT32(newest, numbers_after[count - 2]);
        TEST_ASSERT_EQUAL_UINT32(newest + 1, numbers_after[count - 1]);
      }
    }
  }
}

static void test_separate_failures_do_not_add_up(void) {
  open_log();
  uint32_t number = 1;
  for (uint32_t i = 0; i < 2 * SPEIZ_LOG_MAX_FAILED_BLOCKS; i++) {
    append_ok(number, 1);
    speiz_flash_ram_break_blocks(&ram, 1u << log_.newest.block, SPEIZ_FLASH_RAM_PROG_FAILS);
    append_ok(number + 1, 1);
    number += 2;
  }
}

static void test_restarting_continues_the_same_block(void) {
  const uint32_t expected[] = {1, 1, 2, 3};
  uint32_t boots[MAX_CHUNKS];

  open_log();
  append_ok(1, 2);
  open_log();
  append_ok(3, 1);
  open_log();
  append_ok(4, 1);
  TEST_ASSERT_EQUAL_UINT32(1, ram.erase_calls);
  TEST_ASSERT_EQUAL_UINT32(4, boots_of_all_chunks(boots));
  TEST_ASSERT_EQUAL_UINT32_ARRAY(expected, boots, 4);
}

static void test_restarting_costs_no_history(void) {
  open_log();
  append_ok(1, 100);
  uint32_t erase_calls = ram.erase_calls;
  uint32_t expected = read_all(numbers_before);

  new_chip(4);
  for (uint32_t number = 1; number <= 100; number++) {
    open_log();
    open_log();
    TEST_ASSERT_EQUAL_INT(0, append(number));
  }
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
  TEST_ASSERT_EQUAL_UINT32(expected, read_all(numbers_after));
  TEST_ASSERT_EQUAL_UINT32_ARRAY(numbers_before, numbers_after, expected);
}

static void test_boots_are_counted_across_blocks(void) {
  uint32_t boots[MAX_CHUNKS];
  for (uint32_t number = 1; number <= 100; number++) {
    open_log();
    TEST_ASSERT_EQUAL_UINT32(number, log_.boot_id);
    TEST_ASSERT_EQUAL_INT(0, append(number));
  }
  uint32_t count = read_all(numbers_after);
  TEST_ASSERT_EQUAL_UINT32(count, boots_of_all_chunks(boots));
  TEST_ASSERT_EQUAL_UINT32_ARRAY(numbers_after, boots, count);
}

static void write_chunk(const speiz_chunk_header_t *header) {
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + 4 + 3] = {0};
  uint8_t *payload = chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE;
  const uint8_t *start = speiz_chunk_put_header(payload, header, &log_.newest.block_header);
  uint32_t size = (uint32_t)(payload + 4 - start);
  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, log_.newest.block, log_.write_off, start,
                                      speiz_chunk_size_on_flash(&flash, size)));
  log_.write_off += speiz_chunk_size_on_flash(&flash, size);
}

static void test_new_block_after_127_restarts(void) {
  for (uint32_t restarts = SPEIZ_CHUNK_MAX_RESTARTS - 1; restarts <= SPEIZ_CHUNK_MAX_RESTARTS;
       restarts++) {
    setUp();
    open_log();
    append_ok(1, 1);
    write_chunk(&(speiz_chunk_header_t){.payload_size = 4, .boot_id = 1 + restarts});
    open_log();
    TEST_ASSERT_EQUAL_UINT32(restarts + 2, log_.boot_id);
    append_ok(2, 1);
    TEST_ASSERT_EQUAL_UINT32(restarts < SPEIZ_CHUNK_MAX_RESTARTS ? 0 : 1, log_.newest.block);
    open_log();
    TEST_ASSERT_EQUAL_UINT32(restarts + 3, log_.boot_id);
  }
}

static void test_block_of_another_series_list_is_not_continued(void) {
  open_log();
  append_ok(1, 1);
  TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log_, &flash, 1));
  append_ok(2, 1);
  TEST_ASSERT_EQUAL_UINT32(1, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(2, log_.boot_id);
}

static void test_block_is_continued_behind_anything_unexpected(void) {
  for (uint32_t off = SPEIZ_BLOCK_HEADER_SIZE; off < BLOCK_SIZE; off++) {
    new_chip(1);
    open_log();
    append_ok(1, 3);
    uint32_t end = log_.write_off;

    memory[off] ^= 0x10;
    open_log();
    TEST_ASSERT_EQUAL_UINT32(off < end ? end : off + 1, log_.write_off);
    append_ok(4, 1);
    uint32_t count = read_all(numbers_after);
    TEST_ASSERT_EQUAL_UINT32(off < end ? 3 : 4, count);
    TEST_ASSERT_EQUAL_UINT32(4, numbers_after[count - 1]);
  }
}

static void test_boots_after_a_damaged_chunk_still_count(void) {
  for (uint32_t number = 1; number <= 3; number++) {
    open_log();
    append_ok(number, 1);
  }
  *payload_on_flash(1) ^= 0x01;
  open_log();
  TEST_ASSERT_EQUAL_UINT32(4, log_.boot_id);
}

/* The power fails right behind the header of a new block. */
static void start_a_block_without_a_chunk(void) {
  log_.write_off = BLOCK_SIZE;
  speiz_flash_ram_cut_power_after(&ram, 1 + SPEIZ_BLOCK_HEADER_SIZE / flash.prog_size);
  TEST_ASSERT_EQUAL_INT(-1, append(1));
  speiz_flash_ram_power_on(&ram);
}

static const uint32_t MANY_READS = 10000;

static void start_counting_reads(void) { speiz_flash_ram_fail_read_after(&ram, MANY_READS); }
static uint32_t counted_reads(void) { return MANY_READS - ram.reads_until_error; }

static uint32_t reads_to_open(void) {
  start_counting_reads();
  open_log();
  return counted_reads();
}

static void expect_every_read_error_is_reported(uint32_t protected_block, uint32_t max_reads) {
  uint32_t reads = reads_to_open();
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(max_reads, reads);
  for (uint32_t failing = 0; failing < reads; failing++) {
    speiz_flash_ram_fail_read_after(&ram, failing);
    TEST_ASSERT_EQUAL_INT(-1, speiz_log_open(&log_, &flash, 0));
  }
  open_log();
  TEST_ASSERT_EQUAL_UINT32(protected_block, log_.protected_block);
}

static void test_opening_reads_little_and_reports_every_read_error(void) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, MAX_BLOCK_COUNT, 4);
  open_log();
  append_ok(1, 50);
  uint32_t newest_block = log_.newest.block;
  expect_every_read_error_is_reported(newest_block, 50);

  start_a_block_without_a_chunk();
  expect_every_read_error_is_reported(newest_block, 100);
}

static void test_reading_the_whole_ring_needs_few_reads(void) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, MAX_BLOCK_COUNT, 4);
  open_log();
  append_ok(1, 50);
  start_counting_reads();
  uint32_t chunks = read_all(numbers_after);
  TEST_ASSERT_LESS_THAN_UINT32(7 * chunks, counted_reads());
}

static void test_equal_chunks_of_different_boots_are_both_read(void) {
  open_log();
  append_ok(1, 1);
  open_log();
  append_ok(1, 1);
  TEST_ASSERT_EQUAL_UINT32(2, read_all(numbers_after));
}

static void test_second_try_is_not_mistaken_for_a_chunk_of_the_boot_before(void) {
  open_log();
  append_ok(1, 1);
  open_log();
  speiz_flash_ram_break_blocks(&ram, 1, SPEIZ_FLASH_RAM_PROG_FAILS);
  append_ok(1, 1);
  TEST_ASSERT_EQUAL_UINT32(1, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(2, read_all(numbers_after));
}

static void test_equal_chunks_of_one_boot_are_all_read(void) {
  const uint32_t chunks_in_ring = 24;
  speiz_chunk_header_t header;
  uint32_t count = 0;

  open_log();
  for (uint32_t i = 0; i < chunks_in_ring; i++) {
    append_ok(1, 1);
  }
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  while (speiz_log_next(&log_, &cursor, &header) == 1) {
    count++;
  }
  TEST_ASSERT_GREATER_THAN_UINT32(1, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(chunks_in_ring, count);
}

static void test_equal_chunks_around_a_broken_block_are_all_read(void) {
  uint32_t boots[MAX_CHUNKS];
  for (uint32_t i = 0; FAULTS[i] != SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START; i++) {
    setUp();
    open_log();
    speiz_flash_ram_break_blocks(&ram, 1u << 1, FAULTS[i]);
    uint32_t saved = 0;
    while (log_.newest.block < 2) {
      append_ok(1, 1);
      saved++;
    }
    TEST_ASSERT_EQUAL_UINT32(saved, boots_of_all_chunks(boots));
  }
}

static void test_only_the_same_chunk_counts_as_a_second_copy(void) {
  const speiz_chunk_header_t chunks[] = {
      {.first_time = 5, .boot_id = 1, .payload_size = 3, .series = 1},
      {.first_time = 5, .boot_id = 1, .payload_size = 3, .series = 2, .second_try = true},
      {.first_time = 6, .boot_id = 1, .payload_size = 3, .series = 2, .second_try = true},
      {.first_time = 6, .boot_id = 1, .payload_size = 4, .series = 2, .second_try = true},
      {.first_time = 6, .boot_id = 2, .payload_size = 4, .series = 2, .second_try = true},
      {.first_time = 6, .boot_id = 2, .payload_size = 4, .series = 2},
      {.first_time = 6, .boot_id = 2, .payload_size = 4, .series = 2, .second_try = true},
  };
  uint32_t boots[MAX_CHUNKS];

  open_log();
  append_ok(1, 1);
  for (uint32_t i = 0; i < 7; i++) {
    write_chunk(&chunks[i]);
    TEST_ASSERT_EQUAL_UINT32(i < 6 ? 2 + i : 7, boots_of_all_chunks(boots));
  }
}

static int report_an_error_in_block_0(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                      uint32_t len) {
  int result = ram_prog(ctx, block, off, buf, len);
  return block == 0 ? -1 : result;
}

static void test_chunk_saved_twice_after_a_restart_is_read_once(void) {
  uint32_t boots[MAX_CHUNKS];

  open_log();
  append_ok(1, 1);
  open_log();
  ram_prog = flash.prog;
  flash.prog = report_an_error_in_block_0;
  append_ok(2, 1);
  TEST_ASSERT_EQUAL_UINT32(1, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(2, boots_of_all_chunks(boots));
  TEST_ASSERT_EQUAL_UINT32(2, boots[1]);
}

static int report_an_error_for_chunks_in_block_0(void *ctx, uint32_t block, uint32_t off,
                                                 const void *buf, uint32_t len) {
  int result = ram_prog(ctx, block, off, buf, len);
  return block == 0 && off >= SPEIZ_BLOCK_HEADER_SIZE ? -1 : result;
}

/* Block 0 holds a readable copy, too, but its write was reported as failed. */
static void test_opening_protects_the_newest_copy_of_a_chunk(void) {
  open_log();
  ram_prog = flash.prog;
  flash.prog = report_an_error_for_chunks_in_block_0;
  append_ok(1, 1);
  flash.prog = ram_prog;

  start_a_block_without_a_chunk();
  open_log();
  TEST_ASSERT_EQUAL_UINT32(2, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(1, log_.protected_block);
}

static int (*ram_erase)(void *ctx, uint32_t block);
static uint32_t block_being_erased;

static int remember_erase(void *ctx, uint32_t block) {
  if (ram.powered) {
    block_being_erased = block;
  }
  return ram_erase(ctx, block);
}

static uint32_t read_numbers_and_blocks(uint32_t *numbers, uint32_t *blocks) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  uint32_t count = 0;
  while (speiz_log_next(&log_, &cursor, &header) == 1) {
    blocks[count++] = cursor.place.block;
  }
  TEST_ASSERT_EQUAL_UINT32(count, read_all(numbers));
  return count;
}

static void cut_power_many_times_in_a_row(uint16_t prog_size, uint32_t seed) {
  uint32_t blocks[MAX_CHUNKS];

  new_chip(prog_size);
  ram_erase = flash.erase;
  flash.erase = remember_erase;
  speiz_flash_ram_tear_on_cut(&ram, seed);
  open_log();

  uint32_t number = 1;
  for (uint32_t cut = 0; cut < 100; cut++) {
    uint32_t before;
    seed = seed * 1103515245u + 12345u;
    speiz_flash_ram_cut_power_after(&ram, (seed >> 16) % (400u / prog_size));
    do {
      before = read_numbers_and_blocks(numbers_before, blocks);
      block_being_erased = UINT32_MAX;
    } while (append(number++) == 0);

    speiz_flash_ram_power_on(&ram);
    open_log();
    uint32_t after = read_all(numbers_after);
    uint32_t found = 0;
    for (uint32_t i = 0; i < before; i++) {
      while (found < after && numbers_after[found] < numbers_before[i]) {
        found++;
      }
      if (blocks[i] != block_being_erased) {
        TEST_ASSERT_TRUE(found < after && numbers_after[found] == numbers_before[i]);
      }
    }
    for (uint32_t i = 1; i < after; i++) {
      TEST_ASSERT_GREATER_THAN_UINT32(numbers_after[i - 1], numbers_after[i]);
    }
  }
}

static void test_many_torn_writes_in_a_row_lose_no_saved_chunk(void) {
  for (uint32_t seed = 1; seed <= 4; seed++) {
    cut_power_many_times_in_a_row(1, seed);
    cut_power_many_times_in_a_row(8, seed);
    cut_power_many_times_in_a_row(32, seed);
  }
}

static uint32_t bytes_really_erased;

static int erase_only_the_start(void *ctx, uint32_t block) {
  (void)ctx;
  memset(memory + block * BLOCK_SIZE, 0xFF, bytes_really_erased);
  return 0;
}

static void append_in_a_new_block(uint32_t from, uint32_t count) {
  log_.write_off = BLOCK_SIZE;
  append_ok(from, count);
}

static void test_chunks_left_behind_by_a_bad_erase_are_never_read(void) {
  const uint32_t same_sizes_again = MAX_PAYLOAD;
  const uint32_t expected[] = {4, 5, 6, 1 + same_sizes_again, 2 + same_sizes_again};

  open_log();
  append_in_a_new_block(1, 2);
  bytes_really_erased = log_.write_off;
  append_ok(3, 1);
  append_in_a_new_block(4, 1);
  append_in_a_new_block(5, 1);
  append_in_a_new_block(6, 1);

  flash.erase = erase_only_the_start;
  append_in_a_new_block(1 + same_sizes_again, 2);
  TEST_ASSERT_EQUAL_UINT32(0, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(5, read_all(numbers_after));
  TEST_ASSERT_EQUAL_UINT32_ARRAY(expected, numbers_after, 5);
}

static void expect_chunks(const uint32_t *expected, uint32_t count) {
  TEST_ASSERT_EQUAL_UINT32(count, read_all(numbers_after));
  TEST_ASSERT_EQUAL_UINT32_ARRAY(expected, numbers_after, count);
}

static void test_block_that_cannot_be_erased_keeps_its_chunks(void) {
  const uint32_t expected[] = {1, 2, 4, 5, 6};

  open_log();
  append_in_a_new_block(1, 2);
  append_in_a_new_block(3, 1);
  append_in_a_new_block(4, 1);
  append_in_a_new_block(5, 1);
  speiz_flash_ram_break_blocks(&ram, 1, SPEIZ_FLASH_RAM_ERASE_FAILS);
  append_in_a_new_block(6, 1);
  expect_chunks(expected, 5);
  open_log();
  expect_chunks(expected, 5);
}

static uint32_t chunk_writes;

static int fail_twice(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  if (off < SPEIZ_BLOCK_HEADER_SIZE) {
    return ram_prog(ctx, block, off, buf, len);
  }
  chunk_writes++;
  int result = chunk_writes == 1 ? -1 : ram_prog(ctx, block, off, buf, len);
  return chunk_writes == 2 ? -1 : result;
}

/* Chunk 3 is written to block 2, which fails, to block 0, which only reports a failure, and to
 * block 2 again, because block 1 holds the newest data. So the oldest data is in the middle. */
static void test_blocks_are_read_in_the_order_they_were_started(void) {
  const uint32_t expected[] = {2, 3};

  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, 3, 4);
  open_log();
  append_in_a_new_block(1, 1);
  append_in_a_new_block(2, 1);
  chunk_writes = 0;
  ram_prog = flash.prog;
  flash.prog = fail_twice;
  append_in_a_new_block(3, 1);
  TEST_ASSERT_EQUAL_UINT32(3, chunk_writes);
  TEST_ASSERT_EQUAL_UINT32(2, log_.newest.block);
  expect_chunks(expected, 2);
  open_log();
  expect_chunks(expected, 2);
}

static void test_blocks_are_read_in_the_order_of_their_numbers(void) {
  static uint8_t blocks[BLOCK_COUNT][BLOCK_SIZE];
  uint32_t orders = 0;

  open_log();
  append_ok(1, 20);
  uint32_t count = read_all(numbers_before);
  memcpy(blocks, memory, sizeof blocks);

  for (uint32_t i = 0; i < 256; i++) {
    const uint32_t order[] = {i % 4, i / 4 % 4, i / 16 % 4, i / 64};
    if ((1u << order[0] | 1u << order[1] | 1u << order[2] | 1u << order[3]) != 0xF) {
      continue;
    }
    for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
      memcpy(memory + block * BLOCK_SIZE, blocks[order[block]], BLOCK_SIZE);
    }
    open_log();
    expect_chunks(numbers_before, count);
    orders++;
  }
  TEST_ASSERT_EQUAL_UINT32(4 * 3 * 2, orders);
}

static int report_an_error_in_block_1(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                      uint32_t len) {
  int result = ram_prog(ctx, block, off, buf, len);
  return block == 1 ? -1 : result;
}

static void test_number_of_a_failed_block_is_not_used_again(void) {
  const uint32_t expected[] = {1, 2};

  open_log();
  append_in_a_new_block(1, 1);
  ram_prog = flash.prog;
  flash.prog = report_an_error_in_block_1;
  append_in_a_new_block(2, 1);
  expect_chunks(expected, 2);
}

static void use_other_settings(uint32_t block_size, uint16_t prog_size) {
  ram.block_size = flash.block_size = block_size;
  ram.block_count = flash.block_count = sizeof memory / block_size;
  ram.prog_size = flash.prog_size = prog_size;
}

static void test_flash_written_with_other_settings_is_left_alone(void) {
  static uint8_t before[sizeof memory];
  uint32_t refused = 0;

  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, MAX_BLOCK_COUNT, 4);
  open_log();
  append_ok(1, 50);
  uint32_t count = read_all(numbers_before);
  memcpy(before, memory, sizeof memory);
  uint32_t erase_calls = ram.erase_calls;

  for (uint32_t block_size = 128; block_size <= 1024; block_size *= 2) {
    for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
      if (block_size == BLOCK_SIZE && prog_size == 4) {
        continue;
      }
      use_other_settings(block_size, prog_size);
      TEST_ASSERT_EQUAL_INT(-1, speiz_log_open(&log_, &flash, 0));
      TEST_ASSERT_EQUAL_HEX8_ARRAY(before, memory, sizeof memory);
      refused++;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(4 * 6 - 1, refused);
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);

  use_other_settings(BLOCK_SIZE, 4);
  open_log();
  TEST_ASSERT_EQUAL_UINT32(count, read_all(numbers_after));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_new_chip_is_empty);
  RUN_TEST(test_unusable_flash_settings_are_refused);
  RUN_TEST(test_smallest_flash_settings_work);
  RUN_TEST(test_several_series_come_back_in_order);
  RUN_TEST(test_full_ring_keeps_the_newest_chunks);
  RUN_TEST(test_every_chunk_is_one_flash_write);
  RUN_TEST(test_chunk_sizes_that_cannot_be_stored_are_refused);
  RUN_TEST(test_series_that_cannot_be_stored_are_refused);
  RUN_TEST(test_every_time_comes_back_exactly);
  RUN_TEST(test_block_header_tells_when_the_block_was_started);
  RUN_TEST(test_padding_on_flash_stays_erased);
  RUN_TEST(test_chunks_fill_a_block_to_the_last_byte);
  RUN_TEST(test_damaged_payload_loses_only_that_chunk);
  RUN_TEST(test_damaged_chunk_header_loses_only_that_chunk);
  RUN_TEST(test_damaged_block_header_loses_only_that_block);
  RUN_TEST(test_damaged_blocks_are_used_again);
  RUN_TEST(test_power_cut_at_every_step_loses_no_saved_chunk);
  RUN_TEST(test_power_cut_during_every_save_keeps_the_history);
  RUN_TEST(test_chunk_that_completes_the_one_before_it_is_not_lost);
  RUN_TEST(test_read_error_is_reported);
  RUN_TEST(test_reading_continues_after_a_read_error);
  RUN_TEST(test_two_good_blocks_are_enough_to_keep_saving);
  RUN_TEST(test_chunk_after_a_read_error_in_a_new_header_is_not_lost);
  RUN_TEST(test_restart_between_two_broken_blocks_does_not_stop_saving);
  RUN_TEST(test_every_opening_allows_the_same_number_of_failed_blocks);
  RUN_TEST(test_write_protected_flash_is_noticed);
  RUN_TEST(test_broken_connection_does_not_erase_the_history);
  RUN_TEST(test_failing_writes_never_erase_the_newest_block);
  RUN_TEST(test_failing_chunk_writes_keep_the_history);
  RUN_TEST(test_one_read_error_during_append_does_not_stop_saving);
  RUN_TEST(test_separate_failures_do_not_add_up);
  RUN_TEST(test_restarting_continues_the_same_block);
  RUN_TEST(test_restarting_costs_no_history);
  RUN_TEST(test_boots_are_counted_across_blocks);
  RUN_TEST(test_new_block_after_127_restarts);
  RUN_TEST(test_block_of_another_series_list_is_not_continued);
  RUN_TEST(test_block_is_continued_behind_anything_unexpected);
  RUN_TEST(test_boots_after_a_damaged_chunk_still_count);
  RUN_TEST(test_opening_reads_little_and_reports_every_read_error);
  RUN_TEST(test_reading_the_whole_ring_needs_few_reads);
  RUN_TEST(test_equal_chunks_of_different_boots_are_both_read);
  RUN_TEST(test_second_try_is_not_mistaken_for_a_chunk_of_the_boot_before);
  RUN_TEST(test_equal_chunks_of_one_boot_are_all_read);
  RUN_TEST(test_equal_chunks_around_a_broken_block_are_all_read);
  RUN_TEST(test_only_the_same_chunk_counts_as_a_second_copy);
  RUN_TEST(test_chunk_saved_twice_after_a_restart_is_read_once);
  RUN_TEST(test_opening_protects_the_newest_copy_of_a_chunk);
  RUN_TEST(test_many_torn_writes_in_a_row_lose_no_saved_chunk);
  RUN_TEST(test_chunks_left_behind_by_a_bad_erase_are_never_read);
  RUN_TEST(test_block_that_cannot_be_erased_keeps_its_chunks);
  RUN_TEST(test_blocks_are_read_in_the_order_they_were_started);
  RUN_TEST(test_blocks_are_read_in_the_order_of_their_numbers);
  RUN_TEST(test_number_of_a_failed_block_is_not_used_again);
  RUN_TEST(test_flash_written_with_other_settings_is_left_alone);
  return UNITY_END();
}
