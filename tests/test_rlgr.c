/* SPDX-License-Identifier: MIT */
#include "speiz_crc32c.h"
#include "speiz_rlgr.h"
#include "unity.h"

#include <string.h>

#define MAX_NUMBERS 256u

static uint8_t bytes[MAX_NUMBERS * SPEIZ_RLGR_MAX_BITS / 8 + 8];
static uint32_t numbers[MAX_NUMBERS];
static speiz_rlgr_t rlgr;
static speiz_bit_writer_t writer;
static uint32_t random_state;

static void start(void) {
  writer = (speiz_bit_writer_t){bytes, 0, SPEIZ_FORWARDS};
  speiz_rlgr_start(&rlgr, &writer);
}

void setUp(void) {
  memset(&rlgr, 0, sizeof rlgr);
  random_state = 1;
  start();
}
void tearDown(void) {}

static uint32_t next_random(void) {
  random_state ^= random_state << 13;
  random_state ^= random_state >> 17;
  random_state ^= random_state << 5;
  return random_state;
}

static void check_reading_returns(const uint32_t *expected, uint32_t count) {
  speiz_bit_reader_t reader = {bytes, sizeof bytes, 0, SPEIZ_FORWARDS};
  speiz_rlgr_t reading;
  speiz_rlgr_open(&reading, &reader);
  for (uint32_t i = 0; i < count; i++) {
    TEST_ASSERT_EQUAL_UINT32(expected[i], speiz_rlgr_get(&reading, &reader));
  }
  TEST_ASSERT_EQUAL_UINT16(writer.bits_used, reader.bits_used);
}

static void write_and_check(const uint32_t *list, uint32_t count) {
  start();
  for (uint32_t i = 0; i < count; i++) {
    speiz_rlgr_put(&rlgr, &writer, list[i]);
  }
  speiz_rlgr_finish(&rlgr, &writer);
  check_reading_returns(list, count);
}

/* The expected bytes were calculated by a separate program. They must never change, because devices
 * in the field already store data in this format. */
static void test_format_stays_the_same(void) {
  const uint32_t list[] = {0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 1, 1000, 0xFFFFFFFF, 0, 7, 0, 0};
  const uint8_t expected[] = {0x00, 0x0F, 0xC3, 0x7F, 0xFF, 0x80, 0x00, 0x01, 0xF4,
                              0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x81, 0xC0, 0x00};
  write_and_check(list, 17);
  TEST_ASSERT_EQUAL_UINT16(138, writer.bits_used);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, bytes, sizeof expected);
}

static void test_format_of_a_long_list_stays_the_same(void) {
  for (uint32_t i = 0; i < MAX_NUMBERS; i++) {
    uint32_t choice = next_random();
    numbers[i] = choice % 4 != 0 ? 0 : next_random() >> (20 + choice / 4 % 12);
  }
  write_and_check(numbers, MAX_NUMBERS);
  TEST_ASSERT_EQUAL_UINT16(1267, writer.bits_used);
  TEST_ASSERT_EQUAL_HEX32(0x43A3F95C, speiz_crc32c(0, bytes, (1267 + 7) / 8));
}

static void test_zeros_take_almost_no_space(void) {
  memset(numbers, 0, sizeof numbers);
  write_and_check(numbers, MAX_NUMBERS);
  TEST_ASSERT_LESS_OR_EQUAL_UINT16(4 * 8, writer.bits_used);
}

static void test_levels_continue_after_a_new_start(void) {
  for (uint32_t i = 0; i < MAX_NUMBERS; i++) {
    numbers[i] = 1000 + i % 7;
  }
  write_and_check(numbers, MAX_NUMBERS);
  write_and_check(numbers, 8);
  TEST_ASSERT_LESS_OR_EQUAL_UINT16(9 + 8 * 12, writer.bits_used);
}

static void test_largest_numbers_survive(void) {
  for (uint32_t i = 0; i < MAX_NUMBERS; i++) {
    numbers[i] = UINT32_MAX - i % 2;
  }
  write_and_check(numbers, MAX_NUMBERS);
  TEST_ASSERT_EQUAL_UINT8(208, rlgr.number_level);
}

static void test_longest_run_is_limited(void) {
  const uint32_t zeros = 200000;
  for (uint32_t i = 0; i < zeros; i++) {
    speiz_rlgr_put(&rlgr, &writer, 0);
  }
  speiz_rlgr_put(&rlgr, &writer, 9);
  speiz_rlgr_finish(&rlgr, &writer);
  TEST_ASSERT_EQUAL_UINT8(120 - 6, rlgr.run_level);

  speiz_bit_reader_t reader = {bytes, sizeof bytes, 0, SPEIZ_FORWARDS};
  speiz_rlgr_t reading;
  speiz_rlgr_open(&reading, &reader);
  for (uint32_t i = 0; i < zeros; i++) {
    TEST_ASSERT_EQUAL_UINT32(0, speiz_rlgr_get(&reading, &reader));
  }
  TEST_ASSERT_EQUAL_UINT32(9, speiz_rlgr_get(&reading, &reader));
}

static void test_one_number_never_takes_more_than_the_maximum(void) {
  for (uint32_t run_level = 0; run_level <= 120; run_level++) {
    for (uint32_t number_level = 0; number_level <= 208; number_level += 8) {
      rlgr = (speiz_rlgr_t){(uint8_t)run_level, (uint8_t)number_level, 0, false};
      start();
      uint16_t before = writer.bits_used;
      speiz_rlgr_put(&rlgr, &writer, 0);
      speiz_rlgr_put(&rlgr, &writer, UINT32_MAX);
      speiz_rlgr_finish(&rlgr, &writer);
      TEST_ASSERT_LESS_OR_EQUAL_UINT16(SPEIZ_RLGR_MAX_BITS + (run_level < 8 ? 48 : 0),
                                       writer.bits_used - before);
    }
  }
}

static void test_random_numbers_of_every_size_survive(void) {
  for (uint32_t round = 0; round < 400; round++) {
    uint32_t bits = round % 33;
    uint32_t zeros_in_16 = next_random() % 17;
    for (uint32_t i = 0; i < MAX_NUMBERS; i++) {
      bool zero = bits == 0 || next_random() % 16 < zeros_in_16;
      numbers[i] = zero ? 0 : next_random() >> (32 - bits);
    }
    write_and_check(numbers, next_random() % (MAX_NUMBERS + 1));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_format_stays_the_same);
  RUN_TEST(test_format_of_a_long_list_stays_the_same);
  RUN_TEST(test_zeros_take_almost_no_space);
  RUN_TEST(test_levels_continue_after_a_new_start);
  RUN_TEST(test_largest_numbers_survive);
  RUN_TEST(test_longest_run_is_limited);
  RUN_TEST(test_one_number_never_takes_more_than_the_maximum);
  RUN_TEST(test_random_numbers_of_every_size_survive);
  return UNITY_END();
}
