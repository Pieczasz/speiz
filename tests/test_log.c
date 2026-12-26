/* SPDX-License-Identifier: MIT */
/* A log on a flash that works. What can go wrong is in test_log_faults.c. */
#include "log_helpers.h"

#include <string.h>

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

  speiz_reader_t reader;
  speiz_reader_init(&reader, &flash);
  TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
  TEST_ASSERT_EQUAL_UINT8(SPEIZ_CHUNK_MAX_SERIES, reader.chunk.series);
  TEST_ASSERT_EQUAL_INT(0, speiz_reader_next(&reader));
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
  speiz_reader_t reader;

  for (uint32_t block_start = 0; block_start < count; block_start++) {
    setUp();
    open_log();
    TEST_ASSERT_EQUAL_INT(0, append_at(times[block_start]));
    for (uint32_t i = 0; i < count; i++) {
      TEST_ASSERT_EQUAL_INT(0, append_at(times[i]));
    }

    speiz_reader_init(&reader, &flash);
    TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
    TEST_ASSERT_EQUAL_HEX64(times[block_start], reader.chunk.first_time);
    for (uint32_t i = 0; i < count; i++) {
      TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
      TEST_ASSERT_EQUAL_HEX64(times[i], reader.chunk.first_time);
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

static void test_large_block_and_boot_numbers_work(void) {
  const uint32_t numbers[] = {UINT16_MAX, INT32_MAX};
  for (uint32_t i = 0; i < 2; i++) {
    setUp();
    open_log();
    log_.next_seq = numbers[i] - 1;
    log_.boot_id = numbers[i];
    save_range(1, 20);
    read_all(&before);
    TEST_ASSERT_EQUAL_UINT32(BLOCK_COUNT, before.blocks);
    TEST_ASSERT_GREATER_THAN_UINT32(numbers[i], log_.current.block_header.block_seq);

    open_log();
    TEST_ASSERT_EQUAL_UINT32(log_.current.block, log_.newest_block);
    expect_chunks(before.number, before.chunks);
    save(21);
    TEST_ASSERT_EQUAL_UINT32(21, newest_chunk());
    TEST_ASSERT_EQUAL_UINT32(numbers[i] + 1, after.boot[after.chunks - 1]);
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

#define LARGE_BLOCK_SIZE (128u * 1024)
#define KEPT 128u

/* A chip that keeps only the first and the last 128 bytes of each block, because a whole block does
 * not fit in RAM. The rest reads as damaged. */
static uint8_t *kept_byte(uint32_t block, uint32_t off) {
  bool is_kept = off < KEPT || off >= LARGE_BLOCK_SIZE - KEPT;
  return is_kept ? &memory[block * BLOCK_SIZE + off % BLOCK_SIZE] : NULL;
}

static int read_large_block(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  uint8_t *bytes = buf;
  (void)ctx;
  for (uint32_t i = 0; i < len; i++) {
    const uint8_t *byte = kept_byte(block, off + i);
    bytes[i] = byte != NULL ? *byte : 0;
  }
  return 0;
}

static int prog_large_block(void *ctx, uint32_t block, uint32_t off, const void *buf,
                            uint32_t len) {
  (void)ctx;
  TEST_ASSERT_NOT_NULL(kept_byte(block, off));
  TEST_ASSERT_NOT_NULL(kept_byte(block, off + len - 1));
  memcpy(kept_byte(block, off), buf, len);
  return 0;
}

static int erase_large_block(void *ctx, uint32_t block) {
  (void)ctx;
  memset(memory + block * BLOCK_SIZE, 0xFF, BLOCK_SIZE);
  return 0;
}

/* The STM32F4 has blocks of this size. */
static void test_blocks_of_128_kb_work(void) {
  const uint32_t blocks[] = {0, 0, 0, 1};

  flash.block_size = LARGE_BLOCK_SIZE;
  flash.read = read_large_block;
  flash.prog = prog_large_block;
  flash.erase = erase_large_block;
  open_log();
  save(1);
  open_log();
  TEST_ASSERT_EQUAL_UINT32(LARGE_BLOCK_SIZE - KEPT, log_.write_off);
  save(2);
  open_log();
  save_range(3, 4);
  EXPECT_CHUNKS(1, 2, 3, 4);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(blocks, after.block, 4);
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
    speiz_block_header_write(&flash, block, &log_.current.block_header);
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
  const uint32_t schema_hashes[] = {5, 0x10005, 5};
  const uint32_t blocks[] = {0, 1, 2};
  for (uint32_t i = 0; i < 3; i++) {
    TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log_, &flash, schema_hashes[i]));
    save(1 + i);
  }
  EXPECT_CHUNKS(1, 2, 3);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(blocks, after.block, 3);
}

static void read_while_saving(uint32_t saved_per_read) {
  speiz_reader_t reader;
  uint32_t saved = 0;

  setUp();
  open_log();
  speiz_reader_init(&reader, &flash);
  for (uint32_t i = 0; i < 30; i++) {
    uint32_t last = (uint32_t)reader.chunk.first_time;
    save_range(saved + 1, saved + saved_per_read);
    saved += saved_per_read;
    TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
    if (saved_per_read == 1) {
      TEST_ASSERT_EQUAL_UINT32(last + 1, (uint32_t)reader.chunk.first_time);
    }
    TEST_ASSERT_GREATER_THAN_UINT32(last, (uint32_t)reader.chunk.first_time);
  }

  /* From here on it reads the same as a new reader. */
  uint32_t last = (uint32_t)reader.chunk.first_time;
  read_all(&after);
  for (uint32_t i = 0; i < after.chunks; i++) {
    if (after.number[i] > last) {
      TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
      TEST_ASSERT_EQUAL_UINT32(after.number[i], (uint32_t)reader.chunk.first_time);
    }
  }
  TEST_ASSERT_EQUAL_INT(0, speiz_reader_next(&reader));
}

/* An upload takes long, so in the meantime chunks are saved, and the block that is being read may
 * even be erased. */
static void test_chunks_can_be_saved_while_reading(void) {
  for (uint32_t saved_per_read = 1; saved_per_read <= 20; saved_per_read++) {
    read_while_saving(saved_per_read);
  }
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
  TEST_ASSERT_LESS_THAN_UINT32(MAX_BLOCK_COUNT + 2 * 18, counted_reads()); /* two blocks */

  start_counting_reads();
  read_all(&after);
  TEST_ASSERT_LESS_THAN_UINT32(7 * after.chunks, counted_reads());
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
  RUN_TEST(test_large_block_and_boot_numbers_work);
  RUN_TEST(test_unusable_flash_settings_are_refused);
  RUN_TEST(test_smallest_flash_settings_work);
  RUN_TEST(test_blocks_of_128_kb_work);
  RUN_TEST(test_flash_written_with_other_settings_is_left_alone);
  RUN_TEST(test_one_block_with_other_settings_is_enough_to_refuse_the_flash);
  RUN_TEST(test_restarting_continues_the_same_block);
  RUN_TEST(test_restarting_costs_no_history);
  RUN_TEST(test_boots_are_counted_across_blocks);
  RUN_TEST(test_new_block_after_127_restarts);
  RUN_TEST(test_block_of_another_series_list_is_not_continued);
  RUN_TEST(test_chunks_can_be_saved_while_reading);
  RUN_TEST(test_opening_and_reading_need_few_reads);
  return UNITY_END();
}
