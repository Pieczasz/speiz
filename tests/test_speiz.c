/* SPDX-License-Identifier: MIT */
/* What speiz.h promises, on a flash that works. What can go wrong is in test_speiz_faults.c. */
#include "speiz_helpers.h"

#include <stdio.h>
#include <string.h>

void setUp(void) { new_chip(BLOCK_SIZE, 4); }
void tearDown(void) {}

static void test_version_string_matches_the_numbers(void) {
  char expected[16];
  snprintf(expected, sizeof expected, "%d.%d.%d", SPEIZ_VERSION_MAJOR, SPEIZ_VERSION_MINOR,
           SPEIZ_VERSION_PATCH);
  TEST_ASSERT_EQUAL_STRING(expected, speiz_version());
}

static void test_samples_wait_until_there_are_enough(void) {
  config.save_after_samples = 4;
  open_history();
  for (uint32_t i = 1; i <= 20; i++) {
    add(TEMPERATURE, i * MINUTE, 20);
    TEST_ASSERT_EQUAL_UINT32(i / 4 * 4, count_saved(TEMPERATURE));
  }
}

static void test_samples_wait_until_the_first_one_is_old_enough(void) {
  const uint64_t seconds[] = {1,
                              10000000}; /* the second one makes 15 minutes larger than 32 bits */
  for (uint32_t unit = 0; unit < 2; unit++) {
    setUp();
    config.save_after_time = 15 * MINUTE * seconds[unit];
    open_history();
    for (uint32_t i = 0; i < 50; i++) {
      add(TEMPERATURE, i * MINUTE * seconds[unit], 20);
      TEST_ASSERT_EQUAL_UINT32((i + 1) / 16 * 16, count_saved(TEMPERATURE));
    }
  }
}

static void test_the_limit_that_comes_first_counts(void) {
  config.save_after_samples = 3;
  config.save_after_time = HOUR;
  open_history();
  add(TEMPERATURE, 0, 20);
  add(TEMPERATURE, 1, 20);
  add(TEMPERATURE, 2, 20);
  TEST_ASSERT_EQUAL_UINT32(3, count_saved(TEMPERATURE));
  add(TEMPERATURE, 3, 20);
  add(TEMPERATURE, 3 + HOUR, 20);
  TEST_ASSERT_EQUAL_UINT32(5, count_saved(TEMPERATURE));
}

static void test_1_saves_every_sample_at_once(void) {
  config.save_after_samples = 1;
  open_history();
  for (uint32_t i = 0; i < 40; i++) {
    add(i % 5, DAY - i, noise(i));
    expect_all_saved();
  }
}

static void test_never_more_than_256_samples_wait(void) {
  config.save_after_samples = 1000;
  open_history();
  for (uint32_t i = 0; i < 256; i++) {
    add(TEMPERATURE, i, 20);
  }
  TEST_ASSERT_EQUAL_UINT32(0, count_saved(TEMPERATURE));
  add(TEMPERATURE, 256, 20);
  TEST_ASSERT_EQUAL_UINT32(256, count_saved(TEMPERATURE));
}

static void test_every_add_checks_the_limits_of_all_series(void) {
  config.save_after_time = HOUR;
  open_history();
  add(DOOR, 0, 1);
  for (uint32_t minute = 1; minute < 60; minute++) {
    add(TEMPERATURE, minute * MINUTE, 20);
  }
  TEST_ASSERT_EQUAL_UINT32(0, count_saved(DOOR));
  add(TEMPERATURE, HOUR, 20);
  TEST_ASSERT_EQUAL_UINT32(1, count_saved(DOOR));
  TEST_ASSERT_EQUAL_UINT32(0, count_saved(TEMPERATURE)); /* its first one is 59 minutes old */
}

static void test_full_memory_saves_the_fullest_series(void) {
  config.save_after_time = UINT64_MAX;
  config.memory_size = 300;
  open_history();
  for (uint32_t i = 0; count_saved(NOISE) == 0; i++) {
    add(TEMPERATURE, i, 20);
    add(NOISE, i, noise(i));
    TEST_ASSERT_EQUAL_UINT32(0, count_saved(TEMPERATURE));
  }
}

static void test_save_saves_everything_that_waits(void) {
  config.save_after_time = DAY;
  open_history();
  for (uint32_t i = 0; i < 20; i++) {
    add(TEMPERATURE, i * MINUTE, 20);
    add(NOISE, i * MINUTE, noise(i));
  }
  add(DOOR, HOUR, 1);
  TEST_ASSERT_EQUAL_UINT32(0, ram.prog_calls);
  save();
  expect_all_saved();

  uint32_t writes = ram.prog_calls;
  save(); /* nothing waits anymore */
  TEST_ASSERT_EQUAL_UINT32(writes, ram.prog_calls);
}

static void test_clock_that_is_set_back_saves_what_waits(void) {
  config.save_after_time = HOUR;
  open_history();
  add(TEMPERATURE, 10 * DAY, 20);
  add(DOOR, 10 * DAY, 1);
  add(TEMPERATURE, 9 * DAY, 21);
  TEST_ASSERT_EQUAL_UINT32(1, count_saved(TEMPERATURE));
  TEST_ASSERT_EQUAL_UINT32(1, count_saved(DOOR)); /* otherwise it would wait for a day */

  add(TEMPERATURE, 9 * DAY + HOUR - 1, 22);
  TEST_ASSERT_EQUAL_UINT32(1, count_saved(TEMPERATURE));
  add(TEMPERATURE, 9 * DAY + HOUR, 23);
  expect_all_saved();
}

/* Many devices start at 0 and get the real time later. */
static void test_clock_that_jumps_forward_saves_what_waits(void) {
  const uint64_t now = 1700000000;
  config.save_after_time = HOUR;
  open_history();
  add(DOOR, 0, 1);
  add(TEMPERATURE, MINUTE, 20);
  TEST_ASSERT_EQUAL_UINT32(0, count_saved(TEMPERATURE));
  add(TEMPERATURE, now, 21);
  expect_all_saved();
  add(TEMPERATURE, now + MINUTE, 22);
  TEST_ASSERT_EQUAL_UINT32(2, count_saved(TEMPERATURE));
}

static void test_times_and_values_of_every_size_come_back(void) {
  const uint64_t times[] = {0, 1, UINT32_MAX, (uint64_t)1 << 40, UINT64_MAX - 1, UINT64_MAX};
  const int32_t values[] = {0, -1, INT32_MAX, INT32_MIN};
  config.save_after_samples = 7;
  open_history();
  for (uint32_t i = 0; i < 24; i++) {
    add(NOISE, times[i / 4], values[i % 4]);
  }
  save();
  expect_all_saved();
}

static void test_series_go_from_0_to_126(void) {
  config.save_after_samples = 1;
  open_history();
  add(0, 1, 1);
  add(126, 1, 1);
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_USAGE, try_to_add(127, 1, 1));
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_USAGE, try_to_add(256, 1, 1)); /* the lowest 8 bits are 0 */
  expect_all_saved();
}

static void test_smallest_memory_works_at_every_address(void) {
  const uint32_t size = 56;
  for (uint32_t shift = 0; shift < 8; shift++) {
    setUp();
    config.save_after_time = DAY;
    config.memory = memory + shift;
    config.memory_size = size;
    memory[shift + size] = 0xA5;
    open_history();
    for (uint32_t i = 0; i < 40; i++) {
      add(i % 3, i, noise(i));
    }
    save();
    expect_all_saved();
    TEST_ASSERT_EQUAL_HEX8(0xA5, memory[shift + size]);
  }
}

/* These samples need the most bytes, so the payloads get as large as a block can take. */
static void test_largest_payloads_can_always_be_saved(void) {
  for (uint32_t block_size = 128; block_size <= 512; block_size *= 2) {
    for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
      uint64_t time = 0;
      new_chip(block_size, prog_size);
      config.save_after_time = UINT64_MAX;
      open_history();
      for (uint32_t i = 0; i < 100; i++) {
        time += (uint32_t)noise(3 * i);
        add(NOISE, time, noise(i));
      }
      save();
      TEST_ASSERT_GREATER_THAN_UINT32(10, count_saved(NOISE));
      TEST_ASSERT_TRUE(list[99].saved);
    }
  }
}

static void test_full_flash_only_loses_the_oldest_samples(void) {
  const uint32_t in_three_blocks = 3 * (BLOCK_SIZE - 32) / 16;
  config.save_after_samples = 1;
  open_history();
  for (uint32_t i = 0; i < 200; i++) {
    uint32_t erased_before = ram.erase_calls;
    add(NOISE, i, noise(i));
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(erased_before + 1, ram.erase_calls);

    uint32_t saved = count_saved(NOISE);
    TEST_ASSERT_TRUE(list[i].saved);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(i < in_three_blocks ? i + 1 : in_three_blocks, saved);
  }
}

static void test_other_data_on_the_flash_is_erased(void) {
  for (uint32_t i = 0; i < sizeof chip; i++) {
    chip[i] = (uint8_t)noise(i);
  }
  config.save_after_samples = 1;
  open_history();
  for (uint32_t i = 0; i < 40; i++) {
    add(NOISE, i, noise(i));
    expect_all_saved();
  }
}

static void test_restart_only_loses_what_waits(void) {
  config.save_after_samples = 4;
  for (uint32_t restart = 0; restart < 10; restart++) {
    open_history();
    TEST_ASSERT_EQUAL_UINT32(8 * restart, list_size);
    for (uint32_t i = 0; i < 10; i++) {
      add(TEMPERATURE, restart * HOUR + i, 20);
    }
  }
}

static void test_settings_are_copied(void) {
  config.save_after_samples = 2;
  open_history();
  memset(&config, 0, sizeof config);
  add(TEMPERATURE, 1, 20);
  add(TEMPERATURE, 2, 20);
  expect_all_saved();
}

/* So it goes on after a sleep if these two survive, and a program can have several histories. */
static void test_everything_is_kept_in_the_struct_and_the_memory(void) {
  static uint8_t other_memory[100], saved_memory[100];
  static speiz_t other, saved_history;
  speiz_config_t other_config = config;

  other_config.memory = other_memory;
  other_config.memory_size = sizeof other_memory;
  other_config.save_after_samples = 1000;
  config.save_after_samples = 4;
  config.memory_size = sizeof saved_memory;
  open_history();
  for (uint32_t i = 0; i < 40; i++) {
    add(TEMPERATURE, i, 20);
    TEST_ASSERT_EQUAL_UINT32((i + 1) / 4 * 4, count_saved(TEMPERATURE));

    saved_history = history;
    memcpy(saved_memory, memory, sizeof saved_memory);
    memset(&history, 0xA5, sizeof history);
    memset(memory, 0xA5, sizeof saved_memory);
    TEST_ASSERT_EQUAL_INT(0, speiz_open(&other, &other_config));
    TEST_ASSERT_EQUAL_INT(0, speiz_add(&other, NOISE, i, noise(i)));
    history = saved_history;
    memcpy(memory, saved_memory, sizeof saved_memory);
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_version_string_matches_the_numbers);
  RUN_TEST(test_samples_wait_until_there_are_enough);
  RUN_TEST(test_samples_wait_until_the_first_one_is_old_enough);
  RUN_TEST(test_the_limit_that_comes_first_counts);
  RUN_TEST(test_1_saves_every_sample_at_once);
  RUN_TEST(test_never_more_than_256_samples_wait);
  RUN_TEST(test_every_add_checks_the_limits_of_all_series);
  RUN_TEST(test_full_memory_saves_the_fullest_series);
  RUN_TEST(test_save_saves_everything_that_waits);
  RUN_TEST(test_clock_that_is_set_back_saves_what_waits);
  RUN_TEST(test_clock_that_jumps_forward_saves_what_waits);
  RUN_TEST(test_times_and_values_of_every_size_come_back);
  RUN_TEST(test_series_go_from_0_to_126);
  RUN_TEST(test_smallest_memory_works_at_every_address);
  RUN_TEST(test_largest_payloads_can_always_be_saved);
  RUN_TEST(test_full_flash_only_loses_the_oldest_samples);
  RUN_TEST(test_other_data_on_the_flash_is_erased);
  RUN_TEST(test_restart_only_loses_what_waits);
  RUN_TEST(test_settings_are_copied);
  RUN_TEST(test_everything_is_kept_in_the_struct_and_the_memory);
  return UNITY_END();
}
