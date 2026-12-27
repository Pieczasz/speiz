/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "random.h"
#include "speiz_crc32c.h"
#include "speiz_rlgr.h"
#include "unity.h"

#include <string.h>

#define MAX_NUMBERS 256u
#define FIRST 8u /* a block starts with its header, so offset 0 is never read */
#define SIZE (MAX_NUMBERS * SPEIZ_RLGR_MAX_BITS / 8 + 8)

/* The writer writes to RAM and the reader reads from flash. Here both are the same memory. */
static uint8_t memory[FIRST + SIZE];
static uint8_t *const bytes = memory + FIRST;
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static uint32_t numbers[MAX_NUMBERS];
static speiz_rlgr_t rlgr;
static speiz_bit_writer_t writer;

static void start(void) {
  rlgr.zeros = 0;
  writer = (speiz_bit_writer_t){.first = bytes, .direction = SPEIZ_FORWARDS};
  speiz_rlgr_put_levels(&rlgr, &writer);
}

void setUp(void) {
  speiz_flash_ram_init(&ram, &flash, memory, sizeof memory, 1, 1);
  memset(&rlgr, 0, sizeof rlgr);
  random_state = 1;
  start();
}
void tearDown(void) {}

static speiz_bit_reader_t start_reading(void) {
  return (speiz_bit_reader_t){
      .flash = &flash, .first = FIRST, .size = SIZE, .direction = SPEIZ_FORWARDS};
}

static void check_reading_returns(const uint32_t *expected, uint32_t count) {
  speiz_bit_reader_t reader = start_reading();
  speiz_rlgr_t reading;
  speiz_rlgr_get_levels(&reading, &reader);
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
  check_reading_returns(list, count);
}

/* The expected bytes were calculated by a separate program. If they change, the format on flash
 * changed: raise SPEIZ_FORMAT_VERSION and correct docs/format.md. */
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

static void test_list_is_complete_after_every_number(void) {
  for (uint32_t i = 0; i < MAX_NUMBERS; i++) {
    numbers[i] = next_random() % 16 == 0 ? next_random() : 0;
    speiz_rlgr_put(&rlgr, &writer, numbers[i]);
    check_reading_returns(numbers, i + 1);
  }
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

/* So no part of a number is cut off. */
static void test_every_single_bit_survives_at_every_level(void) {
  for (uint32_t level = 0; level <= 208; level += 8) {
    for (uint32_t bit = 0; bit < 32; bit++) {
      const uint32_t number = 1u << bit;
      rlgr.number_level = (uint8_t)level;
      write_and_check(&number, 1);
    }
  }
}

static void test_longest_run_is_limited(void) {
  const uint32_t zeros = 200000;
  for (uint32_t i = 0; i < zeros; i++) {
    speiz_rlgr_put(&rlgr, &writer, 0);
  }
  speiz_rlgr_put(&rlgr, &writer, 9);
  TEST_ASSERT_EQUAL_UINT8(120 - 6, rlgr.run_level);

  speiz_bit_reader_t reader = start_reading();
  speiz_rlgr_t reading;
  speiz_rlgr_get_levels(&reading, &reader);
  for (uint32_t i = 0; i < zeros; i++) {
    TEST_ASSERT_EQUAL_UINT32(0, speiz_rlgr_get(&reading, &reader));
  }
  TEST_ASSERT_EQUAL_UINT32(9, speiz_rlgr_get(&reading, &reader));
}

static void test_one_number_never_takes_more_than_the_maximum(void) {
  uint32_t most_bits = 0;
  for (uint32_t run_level = 0; run_level <= 120; run_level++) {
    for (uint32_t number_level = 0; number_level <= 208; number_level++) {
      rlgr = (speiz_rlgr_t){.run_level = (uint8_t)run_level, .number_level = (uint8_t)number_level};
      writer.bits_used = 0;
      speiz_rlgr_put(&rlgr, &writer, UINT32_MAX);
      most_bits = writer.bits_used > most_bits ? writer.bits_used : most_bits;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(SPEIZ_RLGR_MAX_BITS, most_bits);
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
  RUN_TEST(test_list_is_complete_after_every_number);
  RUN_TEST(test_zeros_take_almost_no_space);
  RUN_TEST(test_levels_continue_after_a_new_start);
  RUN_TEST(test_largest_numbers_survive);
  RUN_TEST(test_every_single_bit_survives_at_every_level);
  RUN_TEST(test_longest_run_is_limited);
  RUN_TEST(test_one_number_never_takes_more_than_the_maximum);
  RUN_TEST(test_random_numbers_of_every_size_survive);
  return UNITY_END();
}
