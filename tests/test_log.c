/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "random.h"
#include "speiz_log.h"
#include "unity.h"

#include <string.h>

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
} content_t;

static uint8_t memory[BLOCK_SIZE * MAX_BLOCK_COUNT];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_log_t log_;
static content_t before, after;

static int (*ram_prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);

/* Many chips report an error, or damage the data, if the same place is written twice. */
static int prog_only_if_erased(void *ctx, uint32_t block, uint32_t off, const void *buf,
                               uint32_t len) {
  if (off >= SPEIZ_BLOCK_HEADER_SIZE) {
    TEST_ASSERT_EACH_EQUAL_HEX8(0xFF, memory + block * flash.block_size + off, len);
  }
  return ram_prog(ctx, block, off, buf, len);
}

static void new_chip(uint32_t block_count, uint16_t prog_size) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, block_count, prog_size);
  ram.strict = true;
  ram_prog = flash.prog;
  flash.prog = prog_only_if_erased;
}

static void open_log(void) { TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log_, &flash, 0)); }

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
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + MAX_PAYLOAD + 31];
  speiz_chunk_header_t header = make_chunk(number, chunk);
  return speiz_log_append(&log_, &header, chunk);
}

static void save(uint32_t number) { TEST_ASSERT_EQUAL_INT(0, append(number)); }

static void save_range(uint32_t first, uint32_t last) {
  for (uint32_t number = first; number <= last; number++) {
    save(number);
  }
}

static void save_in_new_block(uint32_t number) {
  log_.write_off = BLOCK_SIZE;
  save(number);
}

static void read_all(content_t *content) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  uint32_t count = 0;
  int found;

  content->blocks = 0;
  while ((found = speiz_log_next(&log_, &cursor, &header)) == 1) {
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
    content->number[count] = number;
    content->boot[count] = header.boot_id;
    content->block[count] = cursor.place.block;
    content->blocks += count == 0 || content->block[count] != content->block[count - 1];
    count++;
  }
  TEST_ASSERT_EQUAL_INT(0, found);
  TEST_ASSERT_EQUAL_INT(0, speiz_log_next(&log_, &cursor, &header));
  content->chunks = count;
}

static uint32_t newest_chunk(void) {
  read_all(&after);
  TEST_ASSERT_GREATER_THAN_UINT32(0, after.chunks);
  return after.number[after.chunks - 1];
}

static void expect_chunks(const uint32_t *numbers, uint32_t count) {
  read_all(&after);
  TEST_ASSERT_EQUAL_UINT32(count, after.chunks);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(numbers, after.number, count);
}

/* EXPECT_CHUNKS(1, 3) fails unless exactly the chunks 1 and 3 can be read, in this order. */
#define EXPECT_CHUNKS(...)                                                                         \
  expect_chunks((const uint32_t[]){__VA_ARGS__},                                                   \
                sizeof((const uint32_t[]){__VA_ARGS__}) / sizeof(uint32_t))

#define ALL_BLOCKS UINT32_MAX

void setUp(void) { new_chip(BLOCK_COUNT, 4); }
void tearDown(void) {}

static void test_new_chip_is_empty(void) {
  open_log();
  read_all(&after);
  TEST_ASSERT_EQUAL_UINT32(0, after.chunks);
}

static void test_chunks_of_several_series_come_back_in_order(void) {
  open_log();
  save_range(1, 9);
  EXPECT_CHUNKS(1, 2, 3, 4, 5, 6, 7, 8, 9);
}

static void test_full_ring_keeps_the_newest_chunks(void) {
  for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
    new_chip(BLOCK_COUNT, prog_size);
    open_log();
    for (uint32_t number = 1; number <= 100; number++) {
      save(number);
      read_all(&after);
      TEST_ASSERT_GREATER_OR_EQUAL_UINT32(number < 6 ? number : 6, after.chunks);
      for (uint32_t i = 0; i < after.chunks; i++) {
        TEST_ASSERT_EQUAL_UINT32(number - after.chunks + 1 + i, after.number[i]);
      }
    }
  }
}

static void test_every_chunk_is_one_flash_write(void) {
  open_log();
  save_range(1, 40);
  TEST_ASSERT_EQUAL_UINT32(40 + ram.erase_calls, ram.prog_calls);
}

static int append_zeros(speiz_chunk_header_t header) {
  uint8_t chunk[BLOCK_SIZE] = {0};
  return speiz_log_append(&log_, &header, chunk);
}

static void test_payload_sizes_that_cannot_be_stored_are_refused(void) {
  const uint16_t largest = BLOCK_SIZE - SPEIZ_BLOCK_HEADER_SIZE - SPEIZ_CHUNK_MAX_HEADER_SIZE;
  open_log();
  TEST_ASSERT_EQUAL_INT(0, append_zeros((speiz_chunk_header_t){.payload_size = largest}));
  TEST_ASSERT_EQUAL_INT(-1, append_zeros((speiz_chunk_header_t){.payload_size = largest + 1}));
  TEST_ASSERT_EQUAL_INT(-1, append_zeros((speiz_chunk_header_t){.payload_size = 0}));
  TEST_ASSERT_EQUAL_INT(-1, append_zeros((speiz_chunk_header_t){.payload_size = UINT16_MAX}));
  TEST_ASSERT_EQUAL_UINT32(1, ram.erase_calls);
}

static void test_series_that_cannot_be_stored_are_refused(void) {
  speiz_chunk_header_t header = {.payload_size = 1, .series = SPEIZ_CHUNK_MAX_SERIES};
  open_log();
  TEST_ASSERT_EQUAL_INT(0, append_zeros(header));
  header.series++;
  TEST_ASSERT_EQUAL_INT(-1, append_zeros(header));

  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  TEST_ASSERT_EQUAL_INT(1, speiz_log_next(&log_, &cursor, &header));
  TEST_ASSERT_EQUAL_UINT8(SPEIZ_CHUNK_MAX_SERIES, header.series);
  TEST_ASSERT_EQUAL_INT(0, speiz_log_next(&log_, &cursor, &header));
}

static void test_chunks_fill_a_block_to_the_last_byte(void) {
  const uint16_t payload_size = 25; /* 32 bytes with the header */
  open_log();
  for (uint32_t i = 0; i < (BLOCK_SIZE - SPEIZ_BLOCK_HEADER_SIZE) / 32; i++) {
    TEST_ASSERT_EQUAL_INT(0, append_zeros((speiz_chunk_header_t){.payload_size = payload_size}));
  }
  TEST_ASSERT_EQUAL_UINT32(BLOCK_SIZE, log_.write_off);
  TEST_ASSERT_EQUAL_UINT32(1, ram.erase_calls);
}

static void test_padding_on_flash_stays_erased(void) {
  const uint16_t payload_size = 2; /* 9 bytes with the header */
  new_chip(BLOCK_COUNT, 8);
  open_log();
  TEST_ASSERT_EQUAL_INT(0, append_zeros((speiz_chunk_header_t){.payload_size = payload_size}));
  TEST_ASSERT_EQUAL_UINT32(SPEIZ_BLOCK_HEADER_SIZE + 16, log_.write_off);
  TEST_ASSERT_EACH_EQUAL_HEX8(0xFF, memory + SPEIZ_BLOCK_HEADER_SIZE + 9, 7);
}

static int append_at(uint64_t time) {
  return append_zeros((speiz_chunk_header_t){.first_time = time, .payload_size = 1});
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

static void swap_blocks(uint32_t one, uint32_t other) {
  for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
    uint8_t byte = memory[one * BLOCK_SIZE + i];
    memory[one * BLOCK_SIZE + i] = memory[other * BLOCK_SIZE + i];
    memory[other * BLOCK_SIZE + i] = byte;
  }
}

static void test_blocks_are_read_in_the_order_of_their_numbers(void) {
  open_log();
  save_range(1, 20);
  read_all(&before);
  TEST_ASSERT_EQUAL_UINT32(BLOCK_COUNT, before.blocks);
  for (uint32_t one = 1; one < BLOCK_COUNT; one++) {
    for (uint32_t other = 0; other < one; other++) {
      swap_blocks(one, other);
      open_log();
      expect_chunks(before.number, before.chunks);
    }
  }
}

static void expect_refused(uint32_t block_size, uint32_t block_count, uint16_t prog_size) {
  speiz_flash_t bad = flash;
  bad.block_size = block_size;
  bad.block_count = block_count;
  bad.prog_size = prog_size;
  TEST_ASSERT_EQUAL_INT(-1, speiz_log_open(&log_, &bad, 0));
}

static void test_unusable_flash_settings_are_refused(void) {
  expect_refused(BLOCK_SIZE, 0, 4);
  expect_refused(BLOCK_SIZE, 1, 4);
  expect_refused(BLOCK_SIZE, BLOCK_COUNT, 0);
  expect_refused(BLOCK_SIZE, BLOCK_COUNT, 3);
  expect_refused(BLOCK_SIZE, BLOCK_COUNT, 64);
  expect_refused(SPEIZ_MIN_BLOCK_SIZE / 2, BLOCK_COUNT, 4);
  expect_refused(BLOCK_SIZE - SPEIZ_BLOCK_HEADER_SIZE, BLOCK_COUNT, 4);
}

static void test_smallest_flash_settings_work(void) {
  speiz_flash_ram_init(&ram, &flash, memory, SPEIZ_MIN_BLOCK_SIZE, 2, 1);
  open_log();
  save_range(1, 20);
  TEST_ASSERT_EQUAL_UINT32(20, newest_chunk());
}

static void test_flash_written_with_other_settings_is_left_alone(void) {
  static uint8_t copy[sizeof memory];

  new_chip(MAX_BLOCK_COUNT, 4);
  open_log();
  save_range(1, 50);
  memcpy(copy, memory, sizeof memory);
  uint32_t erase_calls = ram.erase_calls;

  for (uint32_t block_size = 128; block_size <= 1024; block_size *= 2) {
    for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
      bool same = block_size == BLOCK_SIZE && prog_size == 4;
      ram.block_size = flash.block_size = block_size;
      ram.block_count = flash.block_count = sizeof memory / block_size;
      ram.prog_size = flash.prog_size = prog_size;
      TEST_ASSERT_EQUAL_INT(same ? 0 : -1, speiz_log_open(&log_, &flash, 0));
    }
  }
  TEST_ASSERT_EQUAL_HEX8_ARRAY(copy, memory, sizeof memory);
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
}

static void test_one_block_with_other_settings_is_enough_to_refuse_the_flash(void) {
  for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
    setUp();
    open_log();
    save_range(1, 20);
    flash.erase(flash.ctx, block);
    flash.prog_size = 8;
    speiz_block_header_write(&flash, block, &log_.newest.block_header);
    flash.prog_size = 4;
    TEST_ASSERT_EQUAL_INT(-1, speiz_log_open(&log_, &flash, 0));
  }
}

static void test_restarting_continues_the_same_block(void) {
  const uint32_t boots[] = {1, 1, 2, 3};

  open_log();
  save_range(1, 2);
  open_log();
  save(3);
  open_log();
  save(4);
  EXPECT_CHUNKS(1, 2, 3, 4);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(boots, after.boot, 4);
  TEST_ASSERT_EQUAL_UINT32(1, ram.erase_calls);
}

static void test_restarting_costs_no_history(void) {
  open_log();
  save_range(1, 100);
  read_all(&before);
  uint32_t erase_calls = ram.erase_calls;

  setUp();
  for (uint32_t number = 1; number <= 100; number++) {
    open_log();
    open_log();
    save(number);
  }
  expect_chunks(before.number, before.chunks);
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
}

static void test_boots_are_counted_across_blocks(void) {
  for (uint32_t boot = 1; boot <= 100; boot++) {
    open_log();
    TEST_ASSERT_EQUAL_UINT32(boot, log_.boot_id);
    save(boot);
  }
  read_all(&after);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(after.number, after.boot, after.chunks);
}

static void test_new_block_after_127_restarts(void) {
  const uint32_t boots[] = {1, 127, 128, 129};
  const uint32_t blocks[] = {0, 0, 0, 1};

  open_log();
  save(1);
  log_.boot_id = 127;
  save(2);
  open_log();
  save(3);
  open_log();
  save(4);
  EXPECT_CHUNKS(1, 2, 3, 4);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(boots, after.boot, 4);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(blocks, after.block, 4);
}

static void test_block_of_another_series_list_is_not_continued(void) {
  open_log();
  save(1);
  TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log_, &flash, 1));
  save(2);
  TEST_ASSERT_EQUAL_UINT32(1, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(2, log_.boot_id);
}

static const uint32_t MANY_READS = 10000;

static void start_counting_reads(void) { speiz_flash_ram_fail_read_after(&ram, MANY_READS); }
static uint32_t counted_reads(void) { return MANY_READS - ram.reads_until_error; }

static void test_opening_and_reading_need_few_reads(void) {
  new_chip(MAX_BLOCK_COUNT, 4);
  open_log();
  save_range(1, 50);

  start_counting_reads();
  open_log();
  TEST_ASSERT_LESS_THAN_UINT32(MAX_BLOCK_COUNT + 20, counted_reads()); /* the newest block: 18 */

  start_counting_reads();
  read_all(&after);
  TEST_ASSERT_LESS_THAN_UINT32(7 * after.chunks, counted_reads());
}

static uint8_t *payload_on_flash(uint32_t number) {
  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  do {
    TEST_ASSERT_EQUAL_INT(1, speiz_log_next(&log_, &cursor, &header));
  } while (header.first_time != number);
  return memory + cursor.place.block * BLOCK_SIZE + header.payload_off;
}

static void expect_ascending_numbers(void) {
  for (uint32_t i = 1; i < after.chunks; i++) {
    TEST_ASSERT_GREATER_THAN_UINT32(after.number[i - 1], after.number[i]);
  }
}

/* Of everything in `before`, at least the newest block is still there. */
static void expect_only_the_oldest_blocks_are_lost(uint32_t max_blocks) {
  read_all(&after);
  uint32_t lost = before.chunks - after.chunks;
  uint32_t lost_blocks = 0;

  TEST_ASSERT_LESS_THAN_UINT32(before.chunks, lost);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(before.number + lost, after.number, after.chunks);
  for (uint32_t i = 0; i < lost; i++) {
    lost_blocks += before.block[i] != before.block[i + 1];
  }
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(max_blocks, lost_blocks);
  TEST_ASSERT_TRUE(lost == 0 || before.block[lost - 1] != before.block[lost]);
}

/* ---------------------------------------------------------------- damaged data */

static void test_damaged_chunk_loses_only_that_chunk(void) {
  open_log();
  save_range(1, 5);
  uint8_t *payload = payload_on_flash(2);
  uint8_t *payload_size = payload - 2;

  *payload ^= 1;
  EXPECT_CHUNKS(1, 3, 4, 5);
  *payload ^= 1;
  *payload_size ^= 1;
  EXPECT_CHUNKS(1, 3, 4, 5);
}

static void test_boots_after_a_damaged_chunk_still_count(void) {
  for (uint32_t number = 1; number <= 3; number++) {
    open_log();
    save(number);
  }
  *payload_on_flash(1) ^= 1;
  open_log();
  TEST_ASSERT_EQUAL_UINT32(4, log_.boot_id);
}

static void test_block_is_continued_behind_anything_unexpected(void) {
  for (uint32_t off = SPEIZ_BLOCK_HEADER_SIZE; off < BLOCK_SIZE; off++) {
    new_chip(BLOCK_COUNT, 1);
    open_log();
    save_range(1, 3);
    uint32_t end = log_.write_off;
    bool in_a_chunk = off < end;

    memory[off] ^= 0x10;
    open_log();
    TEST_ASSERT_EQUAL_UINT32(in_a_chunk ? end : off + 1, log_.write_off);
    save(4);
    TEST_ASSERT_EQUAL_UINT32(4, newest_chunk());
    TEST_ASSERT_EQUAL_UINT32(in_a_chunk ? 3 : 4, after.chunks);
  }
}

static void test_damaged_block_headers_lose_only_their_blocks(void) {
  for (uint32_t damaged = 0; damaged < 1u << BLOCK_COUNT; damaged++) {
    setUp();
    open_log();
    save_range(1, 20);
    read_all(&before);

    uint32_t left = 0;
    for (uint32_t i = 0; i < before.chunks; i++) {
      left += (damaged >> before.block[i] & 1) == 0;
    }
    for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
      memory[block * BLOCK_SIZE] ^= (uint8_t)(damaged >> block & 1);
    }
    open_log();
    read_all(&after);
    TEST_ASSERT_EQUAL_UINT32(left, after.chunks);

    save_range(21, 60);
    read_all(&after);
    TEST_ASSERT_EQUAL_UINT32(BLOCK_COUNT, after.blocks);
  }
}

/* ---------------------------------------------------------------- power cuts */

static void restart(void) {
  speiz_flash_ram_power_on(&ram);
  open_log();
}

static void cut_power_at_every_step(uint32_t filled, uint16_t prog_size, bool reopen) {
  for (uint32_t cut = 0;; cut++) {
    new_chip(BLOCK_COUNT, prog_size);
    open_log();
    save_range(1, filled);
    read_all(&before);
    uint32_t erase_calls = ram.erase_calls;

    speiz_flash_ram_cut_power_after(&ram, cut);
    if (append(filled + 1) == 0) {
      return;
    }
    bool erased_a_used_block = before.blocks == BLOCK_COUNT && ram.erase_calls > erase_calls;
    speiz_flash_ram_power_on(&ram);
    if (reopen) {
      open_log();
    }
    expect_only_the_oldest_blocks_are_lost(erased_a_used_block ? 1 : 0);
    save(filled + 1);
    TEST_ASSERT_EQUAL_UINT32(filled + 1, newest_chunk());
  }
}

static void test_power_cut_at_every_step_loses_no_saved_chunk(void) {
  for (uint32_t filled = 1; filled <= 30; filled++) {
    cut_power_at_every_step(filled, 8, true);
    cut_power_at_every_step(filled, 8, false);
  }
  cut_power_at_every_step(3, 1, true);
  cut_power_at_every_step(17, 1, true);
}

static void test_block_without_a_chunk_is_not_the_newest(void) {
  open_log();
  save_range(1, 2);
  log_.write_off = BLOCK_SIZE;
  speiz_flash_ram_cut_power_after(&ram, 1 + SPEIZ_BLOCK_HEADER_SIZE / 4);
  TEST_ASSERT_EQUAL_INT(-1, append(3));
  restart();
  TEST_ASSERT_EQUAL_UINT32(0, log_.newest.block);
  save(3);
  TEST_ASSERT_EQUAL_UINT32(0, log_.newest.block);
  save_in_new_block(4);
  TEST_ASSERT_EQUAL_UINT32(1, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(3, log_.newest.block_header.block_seq);
  EXPECT_CHUNKS(1, 2, 3, 4);
}

static uint32_t units_until_cut;

static int cut_power_during_a_chunk(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                    uint32_t len) {
  if (off >= SPEIZ_BLOCK_HEADER_SIZE) {
    speiz_flash_ram_cut_power_after(&ram, units_until_cut);
  }
  return prog_only_if_erased(ctx, block, off, buf, len);
}

static void cut_power_30_times_in_a_row(uint32_t block_count, uint32_t filled) {
  const uint32_t large_chunk = 55;

  new_chip(block_count, 8);
  open_log();
  save_range(1, filled);
  read_all(&before);

  flash.prog = cut_power_during_a_chunk;
  for (uint32_t i = 0; i < 30; i++) {
    TEST_ASSERT_EQUAL_INT(-1, append(large_chunk));
    restart();
  }
  flash.prog = prog_only_if_erased;

  expect_only_the_oldest_blocks_are_lost(1);
  save(large_chunk);
  TEST_ASSERT_EQUAL_UINT32(large_chunk, newest_chunk());
}

static void test_power_cuts_during_the_same_chunk_keep_the_history(void) {
  for (uint32_t block_count = 2; block_count <= MAX_BLOCK_COUNT; block_count += 3) {
    for (uint32_t filled = 41; filled <= 50; filled += 3) {
      for (units_until_cut = 0; units_until_cut < 8; units_until_cut++) {
        cut_power_30_times_in_a_row(block_count, filled);
      }
    }
  }
}

static int (*ram_erase)(void *ctx, uint32_t block);
static uint32_t erased_block;

static int remember_erased_block(void *ctx, uint32_t block) {
  if (ram.powered) {
    erased_block = block;
  }
  return ram_erase(ctx, block);
}

static bool is_readable(uint32_t number) {
  for (uint32_t i = 0; i < after.chunks; i++) {
    if (after.number[i] == number) {
      return true;
    }
  }
  return false;
}

static void tear_100_writes(uint16_t prog_size, uint32_t seed) {
  new_chip(BLOCK_COUNT, prog_size);
  ram_erase = flash.erase;
  flash.erase = remember_erased_block;
  speiz_flash_ram_tear_on_cut(&ram, seed);
  random_state = seed;
  open_log();

  uint32_t number = 1;
  for (uint32_t cut = 0; cut < 100; cut++) {
    speiz_flash_ram_cut_power_after(&ram, next_random() % (400u / prog_size));
    do {
      read_all(&before);
      erased_block = UINT32_MAX;
    } while (append(number++) == 0);

    restart();
    read_all(&after);
    expect_ascending_numbers();
    for (uint32_t i = 0; i < before.chunks; i++) {
      TEST_ASSERT_TRUE(before.block[i] == erased_block || is_readable(before.number[i]));
    }
  }
}

static void test_many_torn_writes_in_a_row_lose_no_saved_chunk(void) {
  for (uint32_t seed = 1; seed <= 4; seed++) {
    tear_100_writes(1, seed);
    tear_100_writes(8, seed);
    tear_100_writes(32, seed);
  }
}

static uint8_t first_byte_on_flash(uint32_t number) {
  uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + MAX_PAYLOAD];
  speiz_chunk_header_t header = make_chunk(number, chunk);
  header.boot_id = log_.boot_id;
  return *speiz_chunk_put_header(chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE, &header,
                                 &log_.newest.block_header);
}

/* The power fails before the last byte of `torn`, and `next` happens to start with this byte. So
 * `torn` becomes valid after all, and a reader continues behind it, which is inside of `next`. */
static void test_chunk_that_completes_the_one_before_it_is_not_lost(void) {
  const uint32_t torn = 25;
  const uint32_t size = 7 + payload_size_of(torn);
  const uint8_t last_byte = payload_byte(torn, payload_size_of(torn) - 1u);

  TEST_ASSERT_EQUAL_UINT32(33, size); /* so that the last byte is alone in its unit */
  for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
    new_chip(BLOCK_COUNT, prog_size);
    open_log();
    save(1);
    speiz_flash_ram_cut_power_after(&ram, 32 / prog_size);
    TEST_ASSERT_EQUAL_INT(-1, append(torn));
    restart();
    EXPECT_CHUNKS(1);

    uint32_t next = torn + 1;
    while (first_byte_on_flash(next) != last_byte || payload_size_of(next) > 20) {
      next++;
    }
    save(next);
    EXPECT_CHUNKS(1, torn, next);
  }
}

/* ---------------------------------------------------------------- read errors */

static uint32_t lying_block;

static int report_an_error(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  int result = prog_only_if_erased(ctx, block, off, buf, len);
  return block == lying_block ? -1 : result;
}

/* Everything can be written into this block, but the flash says that it failed. */
static void report_errors_in_block(uint32_t block) {
  lying_block = block;
  flash.prog = report_an_error;
}

static void test_opening_reports_every_read_error(void) {
  new_chip(MAX_BLOCK_COUNT, 4);
  open_log();
  save_range(1, 50);
  for (uint32_t reads = 0;; reads++) {
    speiz_flash_ram_fail_read_after(&ram, reads);
    int result = speiz_log_open(&log_, &flash, 0);
    if (ram.read_error_armed) {
      TEST_ASSERT_EQUAL_INT(0, result);
      break;
    }
    TEST_ASSERT_EQUAL_INT(-1, result);
  }
}

static void test_reading_continues_after_a_read_error(void) {
  open_log();
  save_range(1, 5);
  report_errors_in_block(0);
  save_range(6, 12); /* chunk 6 is in block 0 and in block 1 */
  read_all(&before);

  for (uint32_t reads = 0; !ram.read_error_armed; reads++) {
    speiz_log_cursor_t cursor = speiz_log_begin(&log_);
    speiz_chunk_header_t header;
    uint32_t errors = 0;
    uint32_t count = 0;
    int found;

    speiz_flash_ram_fail_read_after(&ram, reads);
    while ((found = speiz_log_next(&log_, &cursor, &header)) != 0) {
      if (found == -1) {
        errors++;
      } else {
        TEST_ASSERT_EQUAL_UINT32(before.number[count], (uint32_t)header.first_time);
        count++;
      }
    }
    TEST_ASSERT_EQUAL_UINT32(before.chunks, count);
    TEST_ASSERT_EQUAL_UINT32(ram.read_error_armed ? 0 : 1, errors);
  }
}

static void test_one_read_error_during_append_does_not_stop_saving(void) {
  for (uint32_t block_count = 2; block_count <= BLOCK_COUNT; block_count++) {
    for (uint32_t filled = 1; filled <= 20; filled++) {
      for (uint32_t reads = 0;; reads++) {
        new_chip(block_count, 4);
        open_log();
        save_range(1, filled);

        speiz_flash_ram_fail_read_after(&ram, reads);
        uint32_t newest = append(filled + 1) == 0 ? filled + 1 : filled;
        if (ram.read_error_armed) {
          break;
        }
        TEST_ASSERT_EQUAL_UINT32(newest, newest_chunk());
        save(newest + 1);
        TEST_ASSERT_EQUAL_UINT32(newest + 1, newest_chunk());
        TEST_ASSERT_EQUAL_UINT32(newest, after.number[after.chunks - 2]);
      }
    }
  }
}

/* The chunk cannot be written into block 1, and then block 2 cannot be read. */
static void test_failed_append_leaves_the_newest_block_alone(void) {
  open_log();
  save_range(1, 3);
  log_.write_off = BLOCK_SIZE;
  speiz_flash_ram_break_blocks(&ram, 1u << 1, SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START);
  speiz_flash_ram_fail_read_after(&ram, 2);
  TEST_ASSERT_EQUAL_INT(-1, append(4));
  save(4);
  EXPECT_CHUNKS(1, 2, 3, 4);
}

/* ---------------------------------------------------------------- broken blocks */

static const speiz_flash_ram_fault_t FAULTS[] = {
    SPEIZ_FLASH_RAM_ERASE_FAILS,
    SPEIZ_FLASH_RAM_ERASE_DOES_NOTHING,
    SPEIZ_FLASH_RAM_PROG_FAILS,
    SPEIZ_FLASH_RAM_PROG_STORES_A_WRONG_BIT,
    SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START,
};
#define FAULT_COUNT (sizeof FAULTS / sizeof FAULTS[0])

static void expect_newest_chunks_without_a_gap(uint32_t newest) {
  uint32_t count = newest < 4 ? newest : 4;

  TEST_ASSERT_EQUAL_UINT32(newest, newest_chunk());
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(count, after.chunks);
  TEST_ASSERT_EQUAL_UINT32(newest - count + 1, after.number[after.chunks - count]);
  expect_ascending_numbers();
}

static void save_with_broken_blocks(speiz_flash_ram_fault_t fault, uint32_t broken_blocks,
                                    uint32_t filled, bool strict) {
  new_chip(BLOCK_COUNT, 8);
  ram.strict = strict;
  open_log();
  save_range(1, filled);
  speiz_flash_ram_break_blocks(&ram, broken_blocks, fault);

  for (uint32_t number = filled + 1; number <= filled + 60; number++) {
    save(number);
    expect_newest_chunks_without_a_gap(number);
    if (number % 7 == 0) {
      open_log();
      expect_newest_chunks_without_a_gap(number);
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

/* The next append finds the same two broken blocks again. */
static void test_read_error_behind_two_broken_blocks_does_not_stop_saving(void) {
  for (uint32_t i = 0; i < FAULT_COUNT; i++) {
    for (uint32_t reads = 0;; reads++) {
      new_chip(MAX_BLOCK_COUNT, 4);
      open_log();
      save(1);
      log_.write_off = BLOCK_SIZE;
      speiz_flash_ram_break_blocks(&ram, 1u << 1 | 1u << 2, FAULTS[i]);

      speiz_flash_ram_fail_read_after(&ram, reads);
      bool saved = append(2) == 0;
      if (ram.read_error_armed) {
        break;
      }
      if (!saved) {
        save(2);
      }
      TEST_ASSERT_EQUAL_UINT32(2, newest_chunk());
    }
  }
}

static void test_nothing_is_written_after_4_failed_blocks_until_the_next_start(void) {
  open_log();
  save_range(1, 20);
  uint32_t erase_calls = ram.erase_calls;

  for (uint32_t start = 1; start <= 3; start++) {
    speiz_flash_ram_break_blocks(&ram, ALL_BLOCKS, SPEIZ_FLASH_RAM_PROG_FAILS);
    for (uint32_t i = 0; i < 50; i++) {
      TEST_ASSERT_EQUAL_INT(-1, append(21));
    }
    TEST_ASSERT_EQUAL_UINT32(erase_calls + start * SPEIZ_LOG_MAX_FAILED_BLOCKS, ram.erase_calls);

    speiz_flash_ram_break_blocks(&ram, 0, SPEIZ_FLASH_RAM_PROG_FAILS);
    TEST_ASSERT_EQUAL_INT(-1, append(21));
    open_log();
  }
  save(21);
  TEST_ASSERT_EQUAL_UINT32(21, newest_chunk());
}

static void fail_to_save(speiz_flash_ram_fault_t fault, uint32_t block_count, uint32_t filled) {
  new_chip(block_count, 4);
  open_log();
  save_range(1, filled);
  read_all(&before);

  speiz_flash_ram_break_blocks(&ram, ALL_BLOCKS, fault);
  for (uint32_t i = 0; i < 5; i++) {
    TEST_ASSERT_EQUAL_INT(-1, append(filled + 1));
    expect_only_the_oldest_blocks_are_lost(SPEIZ_LOG_MAX_FAILED_BLOCKS);
    open_log();
    expect_only_the_oldest_blocks_are_lost(SPEIZ_LOG_MAX_FAILED_BLOCKS);
  }

  speiz_flash_ram_break_blocks(&ram, 0, fault);
  save(filled + 1);
  TEST_ASSERT_EQUAL_UINT32(filled + 1, newest_chunk());
  TEST_ASSERT_EQUAL_UINT32(filled, after.number[after.chunks - 2]);
}

static void test_failing_writes_lose_only_the_oldest_blocks(void) {
  for (uint32_t block_count = 2; block_count <= MAX_BLOCK_COUNT; block_count++) {
    for (uint32_t filled = 1; filled <= 50; filled++) {
      fail_to_save(SPEIZ_FLASH_RAM_PROG_FAILS, block_count, filled);
      fail_to_save(SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START, block_count, filled);
    }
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
  save_range(1, 20);
  read_all(&before);
  flash.erase = ignore_erase;
  flash.prog = ignore_prog;
  TEST_ASSERT_EQUAL_INT(-1, append(21));
  expect_only_the_oldest_blocks_are_lost(0);
}

static uint32_t bytes_really_erased;

static int erase_only_the_start(void *ctx, uint32_t block) {
  (void)ctx;
  memset(memory + block * BLOCK_SIZE, 0xFF, bytes_really_erased);
  return 0;
}

/* Chunk 3 stays on the flash behind two new chunks that are as large as the old ones. */
static void test_chunks_left_behind_by_a_bad_erase_are_never_read(void) {
  const uint32_t same_size_again = MAX_PAYLOAD;

  open_log();
  save_range(1, 2);
  bytes_really_erased = log_.write_off;
  save(3);
  save_in_new_block(4);
  save_in_new_block(5);
  save_in_new_block(6);

  flash.erase = erase_only_the_start;
  save_in_new_block(1 + same_size_again);
  save(2 + same_size_again);
  TEST_ASSERT_EQUAL_UINT32(0, log_.newest.block);
  EXPECT_CHUNKS(4, 5, 6, 1 + same_size_again, 2 + same_size_again);
}

static void test_block_that_cannot_be_erased_keeps_its_chunks(void) {
  open_log();
  save_range(1, 2);
  save_in_new_block(3);
  save_in_new_block(4);
  save_in_new_block(5);
  speiz_flash_ram_break_blocks(&ram, 1u << 0, SPEIZ_FLASH_RAM_ERASE_FAILS);
  save_in_new_block(6);
  EXPECT_CHUNKS(1, 2, 4, 5, 6);
  open_log();
  EXPECT_CHUNKS(1, 2, 4, 5, 6);
}

static void test_number_of_a_failed_block_is_not_used_again(void) {
  open_log();
  save(1);
  report_errors_in_block(1);
  save_in_new_block(2);
  TEST_ASSERT_EQUAL_UINT32(2, log_.newest.block);
  TEST_ASSERT_EQUAL_UINT32(3, log_.newest.block_header.block_seq);
  EXPECT_CHUNKS(1, 2);
}

/* ---------------------------------------------------------------- chunks that are saved twice */

static void test_chunk_saved_twice_is_read_once(void) {
  open_log();
  save(1);
  open_log();
  report_errors_in_block(0);
  save(2);
  TEST_ASSERT_EQUAL_UINT32(1, log_.newest.block);
  EXPECT_CHUNKS(1, 2);
  TEST_ASSERT_EQUAL_UINT32(2, after.boot[1]);
}

static void test_equal_chunks_of_different_boots_are_both_read(void) {
  open_log();
  save(1);
  open_log();
  save(1);
  open_log();
  speiz_flash_ram_break_blocks(&ram, 1u << 0, SPEIZ_FLASH_RAM_PROG_FAILS);
  save(1);
  TEST_ASSERT_EQUAL_UINT32(1, log_.newest.block);
  EXPECT_CHUNKS(1, 1, 1);
}

/* If the clock stands still, only `second_try` tells a copy from an equal chunk. With the last
 * fault nothing is written the first time, so a second try behind an equal chunk is skipped. */
static void test_equal_chunks_of_one_boot_are_all_read(void) {
  for (uint32_t i = 0; i < FAULT_COUNT - 1; i++) {
    for (uint32_t broken_blocks = 0; broken_blocks <= 1u << 1; broken_blocks += 1u << 1) {
      uint32_t saved = 0;
      setUp();
      open_log();
      speiz_flash_ram_break_blocks(&ram, broken_blocks, FAULTS[i]);
      while (log_.newest.block < 2) {
        save(1);
        saved++;
      }
      read_all(&after);
      TEST_ASSERT_EQUAL_UINT32(saved, after.chunks);
    }
  }
}

static void test_only_the_same_chunk_counts_as_a_copy(void) {
  const speiz_chunk_header_t chunks[] = {
      {.first_time = 5, .boot_id = 1, .payload_size = 3, .series = 1},
      {.first_time = 5, .boot_id = 1, .payload_size = 3, .series = 2, .second_try = true},
      {.first_time = 6, .boot_id = 1, .payload_size = 3, .series = 2, .second_try = true},
      {.first_time = 6, .boot_id = 1, .payload_size = 4, .series = 2, .second_try = true},
      {.first_time = 6, .boot_id = 2, .payload_size = 4, .series = 2, .second_try = true},
      {.first_time = 6, .boot_id = 2, .payload_size = 4, .series = 2},
      {.first_time = 6, .boot_id = 2, .payload_size = 4, .series = 2, .second_try = true},
  };
  const uint32_t count = sizeof chunks / sizeof chunks[0];
  uint32_t found = 0;

  open_log();
  for (uint32_t i = 0; i < count; i++) {
    uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + 4 + 3] = {0};
    speiz_chunk_header_t header = chunks[i];
    log_.boot_id = header.boot_id;
    log_.write_failed = header.second_try;
    TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log_, &header, chunk));
  }

  speiz_log_cursor_t cursor = speiz_log_begin(&log_);
  speiz_chunk_header_t header;
  while (speiz_log_next(&log_, &cursor, &header) == 1) {
    TEST_ASSERT_EQUAL_UINT64(chunks[found].first_time, header.first_time);
    TEST_ASSERT_EQUAL(chunks[found].second_try, header.second_try);
    found++;
  }
  TEST_ASSERT_EQUAL_UINT32(count - 1, found);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_new_chip_is_empty);
  RUN_TEST(test_chunks_of_several_series_come_back_in_order);
  RUN_TEST(test_full_ring_keeps_the_newest_chunks);
  RUN_TEST(test_every_chunk_is_one_flash_write);
  RUN_TEST(test_payload_sizes_that_cannot_be_stored_are_refused);
  RUN_TEST(test_series_that_cannot_be_stored_are_refused);
  RUN_TEST(test_chunks_fill_a_block_to_the_last_byte);
  RUN_TEST(test_padding_on_flash_stays_erased);
  RUN_TEST(test_every_time_comes_back_exactly);
  RUN_TEST(test_block_header_tells_when_the_block_was_started);
  RUN_TEST(test_blocks_are_read_in_the_order_of_their_numbers);
  RUN_TEST(test_unusable_flash_settings_are_refused);
  RUN_TEST(test_smallest_flash_settings_work);
  RUN_TEST(test_flash_written_with_other_settings_is_left_alone);
  RUN_TEST(test_one_block_with_other_settings_is_enough_to_refuse_the_flash);
  RUN_TEST(test_restarting_continues_the_same_block);
  RUN_TEST(test_restarting_costs_no_history);
  RUN_TEST(test_boots_are_counted_across_blocks);
  RUN_TEST(test_new_block_after_127_restarts);
  RUN_TEST(test_block_of_another_series_list_is_not_continued);
  RUN_TEST(test_opening_and_reading_need_few_reads);

  RUN_TEST(test_damaged_chunk_loses_only_that_chunk);
  RUN_TEST(test_boots_after_a_damaged_chunk_still_count);
  RUN_TEST(test_block_is_continued_behind_anything_unexpected);
  RUN_TEST(test_damaged_block_headers_lose_only_their_blocks);

  RUN_TEST(test_power_cut_at_every_step_loses_no_saved_chunk);
  RUN_TEST(test_block_without_a_chunk_is_not_the_newest);
  RUN_TEST(test_power_cuts_during_the_same_chunk_keep_the_history);
  RUN_TEST(test_many_torn_writes_in_a_row_lose_no_saved_chunk);
  RUN_TEST(test_chunk_that_completes_the_one_before_it_is_not_lost);

  RUN_TEST(test_opening_reports_every_read_error);
  RUN_TEST(test_reading_continues_after_a_read_error);
  RUN_TEST(test_one_read_error_during_append_does_not_stop_saving);
  RUN_TEST(test_failed_append_leaves_the_newest_block_alone);

  RUN_TEST(test_two_good_blocks_are_enough_to_keep_saving);
  RUN_TEST(test_read_error_behind_two_broken_blocks_does_not_stop_saving);
  RUN_TEST(test_nothing_is_written_after_4_failed_blocks_until_the_next_start);
  RUN_TEST(test_failing_writes_lose_only_the_oldest_blocks);
  RUN_TEST(test_write_protected_flash_is_noticed);
  RUN_TEST(test_chunks_left_behind_by_a_bad_erase_are_never_read);
  RUN_TEST(test_block_that_cannot_be_erased_keeps_its_chunks);
  RUN_TEST(test_number_of_a_failed_block_is_not_used_again);

  RUN_TEST(test_chunk_saved_twice_is_read_once);
  RUN_TEST(test_equal_chunks_of_different_boots_are_both_read);
  RUN_TEST(test_equal_chunks_of_one_boot_are_all_read);
  RUN_TEST(test_only_the_same_chunk_counts_as_a_copy);
  return UNITY_END();
}
