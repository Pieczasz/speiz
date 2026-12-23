/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_block.h"
#include "speiz_bytes.h"
#include "speiz_crc32c.h"
#include "speiz_ring.h"
#include "unity.h"

#define BLOCK_SIZE 256u
#define BLOCK_COUNT 4u

static uint8_t memory[BLOCK_SIZE * BLOCK_COUNT];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_ring_t ring;

void setUp(void) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, 4);
  ram.strict = true;
}
void tearDown(void) {}

static void write_header(uint32_t block, uint32_t seq, uint32_t boot_id) {
  speiz_block_header_t header = {.block_seq = seq, .boot_id = boot_id};
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_encode(&header, bytes);
  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, block, 0, bytes, sizeof bytes));
}

static void write_torn_header(uint32_t block, uint32_t seq, uint32_t units) {
  speiz_block_header_t header = {.block_seq = seq};
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_encode(&header, bytes);
  speiz_flash_ram_cut_power_after(&ram, units);
  TEST_ASSERT_EQUAL_INT(-1, flash.prog(flash.ctx, block, 0, bytes, sizeof bytes));
  speiz_flash_ram_power_on(&ram);
}

static void expect_ring(uint32_t used, uint32_t oldest, uint32_t newest, uint32_t newest_seq) {
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
  TEST_ASSERT_EQUAL_UINT32(used, ring.used_blocks);
  TEST_ASSERT_EQUAL_UINT32(oldest, ring.oldest_block);
  TEST_ASSERT_EQUAL_UINT32(newest, ring.newest_block);
  TEST_ASSERT_EQUAL_HEX32(newest_seq, ring.newest_seq);
}

static void test_empty_chip_has_no_used_blocks(void) {
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
  TEST_ASSERT_EQUAL_UINT32(0, ring.used_blocks);
  TEST_ASSERT_EQUAL_UINT32(0, ring.unsupported_blocks);
}

static void test_single_block_is_both_oldest_and_newest(void) {
  write_header(2, 1, 9);
  expect_ring(1, 2, 2, 1);
  TEST_ASSERT_EQUAL_UINT32(9, ring.newest_boot_id);
}

static void test_partly_filled_ring(void) {
  write_header(0, 1, 1);
  write_header(1, 2, 1);
  write_header(2, 3, 2);
  expect_ring(3, 0, 2, 3);
  TEST_ASSERT_EQUAL_UINT32(2, ring.newest_boot_id);
}

static void test_ring_that_has_started_overwriting(void) {
  write_header(0, 7, 3);
  write_header(1, 8, 4);
  write_header(2, 5, 1);
  write_header(3, 6, 2);
  expect_ring(4, 2, 1, 8);
  TEST_ASSERT_EQUAL_UINT32(4, ring.newest_boot_id);
}

static void test_every_position_also_when_the_counter_wraps(void) {
  for (uint32_t first_seq = 0xFFFFFFF8u; first_seq != 8; first_seq++) {
    for (uint32_t oldest = 0; oldest < BLOCK_COUNT; oldest++) {
      setUp();
      for (uint32_t i = 0; i < BLOCK_COUNT; i++)
        write_header((oldest + i) % BLOCK_COUNT, first_seq + i, 1);
      expect_ring(BLOCK_COUNT, oldest, (oldest + BLOCK_COUNT - 1) % BLOCK_COUNT,
                  first_seq + BLOCK_COUNT - 1);
    }
  }
}

static void test_torn_newest_header_falls_back_to_the_block_before(void) {
  for (uint32_t units = 0; units < SPEIZ_BLOCK_HEADER_SIZE / 4; units++) {
    setUp();
    write_header(0, 1, 1);
    write_header(1, 2, 1);
    write_torn_header(2, 3, units);
    expect_ring(2, 0, 1, 2);
  }
}

static void test_corrupt_block_in_the_middle_is_skipped(void) {
  write_header(0, 1, 1);
  write_header(1, 2, 1);
  write_header(2, 3, 1);
  memory[1 * BLOCK_SIZE + 8] ^= 0x01;
  expect_ring(2, 0, 2, 3);
}

static void test_unsupported_block_is_counted_but_not_used(void) {
  write_header(0, 1, 1);
  write_header(1, 2, 1);
  uint8_t *newer_version = memory + 1 * BLOCK_SIZE;
  newer_version[4] = SPEIZ_FORMAT_MAJOR + 1;
  put_le32(newer_version + 28, speiz_crc32c(0, newer_version, 28));

  expect_ring(1, 0, 0, 1);
  TEST_ASSERT_EQUAL_UINT32(1, ring.unsupported_blocks);
}

static void test_scan_only_reads(void) {
  write_header(0, 1, 1);
  uint32_t prog_calls = ram.prog_calls;
  expect_ring(1, 0, 0, 1);
  TEST_ASSERT_EQUAL_UINT32(prog_calls, ram.prog_calls);
  TEST_ASSERT_EQUAL_UINT32(0, ram.erase_calls);
}

static void test_read_error_is_reported(void) {
  ram.powered = false;
  TEST_ASSERT_EQUAL_INT(-1, speiz_ring_scan(&ring, &flash));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_empty_chip_has_no_used_blocks);
  RUN_TEST(test_single_block_is_both_oldest_and_newest);
  RUN_TEST(test_partly_filled_ring);
  RUN_TEST(test_ring_that_has_started_overwriting);
  RUN_TEST(test_every_position_also_when_the_counter_wraps);
  RUN_TEST(test_torn_newest_header_falls_back_to_the_block_before);
  RUN_TEST(test_corrupt_block_in_the_middle_is_skipped);
  RUN_TEST(test_unsupported_block_is_counted_but_not_used);
  RUN_TEST(test_scan_only_reads);
  RUN_TEST(test_read_error_is_reported);
  return UNITY_END();
}
