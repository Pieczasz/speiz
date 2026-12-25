/* SPDX-License-Identifier: MIT */
#include "speiz_bits.h"
#include "unity.h"

#include <string.h>

static uint8_t bytes[8];

void setUp(void) { memset(bytes, 0xFF, sizeof bytes); }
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
      .first = bytes + first, .size = sizeof bytes, .direction = direction};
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
  check_round_trip(sizeof bytes - 1, SPEIZ_BACKWARDS);
}

static void test_bits_after_the_end_are_zero_but_count_as_used(void) {
  speiz_bit_reader_t reader = {.first = bytes, .size = 1, .direction = SPEIZ_FORWARDS};
  TEST_ASSERT_EQUAL_HEX32(0xFF0, speiz_get_bits(&reader, 12));
  TEST_ASSERT_EQUAL_UINT16(12, reader.bits_used);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_bits_fill_bytes_from_the_highest_bit);
  RUN_TEST(test_backwards_fills_the_bytes_before_the_first);
  RUN_TEST(test_only_the_lowest_bits_are_written);
  RUN_TEST(test_reading_returns_what_was_written);
  RUN_TEST(test_bits_after_the_end_are_zero_but_count_as_used);
  return UNITY_END();
}
