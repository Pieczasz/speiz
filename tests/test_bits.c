/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_bits.h"
#include "unity.h"

#define FIRST 8u /* a block starts with its header, so offset 0 is never read */
#define SIZE 8u

/* The writer writes to RAM and the reader reads from flash. Here both are the same memory. */
static uint8_t memory[FIRST + SIZE + 8];
static uint8_t *const bytes = memory + FIRST;
static speiz_flash_ram_t ram;
static speiz_flash_t flash;

void setUp(void) { speiz_flash_ram_init(&ram, &flash, memory, sizeof memory, 1, 1); }
void tearDown(void) {}

static void test_bits_fill_bytes_from_the_highest_bit(void) {
  speiz_bit_writer_t writer = {.first = bytes, .direction = SPEIZ_FORWARDS};
  speiz_put_bits(&writer, 1, 1);
  speiz_put_bits(&writer, 2, 3);
  speiz_put_bits(&writer, 0xABC, 12);
  const uint8_t expected[4] = {0xAA, 0xBC, 0xFF, 0xFF};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, bytes, 4);
  TEST_ASSERT_EQUAL_UINT16(16, writer.bits_used);
}

static void test_backwards_fills_the_bytes_before_the_first(void) {
  speiz_bit_writer_t writer = {.first = bytes + 3, .direction = SPEIZ_BACKWARDS};
  speiz_put_bits(&writer, 0x123456, 24);
  const uint8_t expected[5] = {0xFF, 0x56, 0x34, 0x12, 0xFF};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, bytes, 5);
}

static void test_only_the_lowest_bits_are_written(void) {
  speiz_bit_writer_t writer = {.first = bytes, .direction = SPEIZ_FORWARDS};
  speiz_put_bits(&writer, 0xFFFFFFF5, 4);
  speiz_put_bits(&writer, 0xFFFFFFFF, 0);
  TEST_ASSERT_EQUAL_HEX8(0x50, bytes[0]);
  TEST_ASSERT_EQUAL_UINT16(4, writer.bits_used);
}

static void check_round_trip(uint32_t first, int16_t direction) {
  speiz_bit_writer_t writer = {.first = bytes + first, .direction = direction};
  speiz_bit_reader_t reader = {
      .flash = &flash, .first = FIRST + first, .size = SIZE, .direction = direction};
  speiz_put_bits(&writer, 5, 3);
  speiz_put_bits(&writer, 0xDEADBEEF, 32);
  speiz_put_bits(&writer, 0, 1);
  speiz_put_bits(&writer, 0x12345, 20);
  TEST_ASSERT_EQUAL_HEX32(5, speiz_get_bits(&reader, 3));
  TEST_ASSERT_EQUAL_HEX32(0xDEADBEEF, speiz_get_bits(&reader, 32));
  TEST_ASSERT_EQUAL_HEX32(0, speiz_get_bits(&reader, 1));
  TEST_ASSERT_EQUAL_HEX32(0x12345, speiz_get_bits(&reader, 20));
  TEST_ASSERT_EQUAL_UINT16(writer.bits_used, reader.bits_used);
}

static void test_reading_returns_what_was_written(void) {
  check_round_trip(0, SPEIZ_FORWARDS);
  check_round_trip(SIZE - 1, SPEIZ_BACKWARDS);
}

static int (*ram_read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);

static int read_behind_64_kb(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  return ram_read(ctx, block, off - 0x10000, buf, len);
}

static void test_payload_can_be_behind_the_first_64_kb(void) {
  speiz_bit_reader_t reader = {
      .flash = &flash, .first = 0x10000 + FIRST, .size = SIZE, .direction = SPEIZ_FORWARDS};
  ram_read = flash.read;
  flash.read = read_behind_64_kb;
  bytes[0] = 0x5A;
  TEST_ASSERT_EQUAL_HEX32(0x5A, speiz_get_bits(&reader, 8));
}

static void test_bits_after_the_end_are_zero_but_count_as_used(void) {
  speiz_bit_reader_t reader = {
      .flash = &flash, .first = FIRST, .size = 1, .direction = SPEIZ_FORWARDS};
  TEST_ASSERT_EQUAL_HEX32(0xFF0, speiz_get_bits(&reader, 12));
  TEST_ASSERT_EQUAL_UINT16(12, reader.bits_used);
}

static void test_8_bytes_are_read_at_once_and_errors_are_remembered(void) {
  speiz_bit_reader_t reader = {
      .flash = &flash, .first = FIRST + 4, .size = 12, .direction = SPEIZ_FORWARDS};
  speiz_flash_ram_fail_read_after(&ram, 1);
  speiz_get_bits(&reader, 32);
  TEST_ASSERT_EQUAL_UINT32(0, ram.reads_until_error);
  TEST_ASSERT_FALSE(reader.has_failed);
  speiz_get_bits(&reader, 1);
  TEST_ASSERT_TRUE(reader.has_failed);
  speiz_get_bits(&reader, 32);
  TEST_ASSERT_TRUE(reader.has_failed);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_bits_fill_bytes_from_the_highest_bit);
  RUN_TEST(test_backwards_fills_the_bytes_before_the_first);
  RUN_TEST(test_only_the_lowest_bits_are_written);
  RUN_TEST(test_reading_returns_what_was_written);
  RUN_TEST(test_payload_can_be_behind_the_first_64_kb);
  RUN_TEST(test_bits_after_the_end_are_zero_but_count_as_used);
  RUN_TEST(test_8_bytes_are_read_at_once_and_errors_are_remembered);
  return UNITY_END();
}
