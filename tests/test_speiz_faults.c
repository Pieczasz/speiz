/* SPDX-License-Identifier: MIT */
/* What speiz.h promises when the power or the flash fails, or the program has a mistake. */
#include "speiz_helpers.h"

void setUp(void) { new_chip(BLOCK_SIZE, 4); }
void tearDown(void) {}

/* After this error every call returns it, and nothing is written. */
static void expect_refused(int error) {
  uint32_t writes = ram.prog_calls + ram.erase_calls;
  speiz_sample_t sample;

  TEST_ASSERT_EQUAL_INT(error, speiz_open(&history, &config));
  TEST_ASSERT_EQUAL_INT(error, speiz_read(&history, 0, &sample, 1));
  TEST_ASSERT_EQUAL_INT(error, speiz_add(&history, TEMPERATURE, 1, 20));
  TEST_ASSERT_EQUAL_INT(error, speiz_save(&history));
  TEST_ASSERT_EQUAL_UINT32(writes, ram.prog_calls + ram.erase_calls);
}

static void test_settings_without_a_limit_are_refused(void) {
  config.save_after_samples = 0;
  config.save_after_time = 0;
  expect_refused(SPEIZ_ERROR_USAGE);
}

static void test_too_little_memory_is_refused(void) {
  config.save_after_samples = 1;
  for (uint32_t size = 1; size < 56; size++) {
    config.memory_size = size;
    expect_refused(SPEIZ_ERROR_USAGE);
  }
  config.memory_size = sizeof memory;
  config.memory = NULL;
  expect_refused(SPEIZ_ERROR_USAGE);
}

static void test_flash_that_cannot_be_used_is_refused(void) {
  config.save_after_samples = 1;
  config.flash = NULL;
  expect_refused(SPEIZ_ERROR_USAGE);
  config.flash = &flash;
  flash.block_count = 1;
  expect_refused(SPEIZ_ERROR_USAGE);
  flash.block_count = BLOCK_COUNT;
  flash.block_size = 2 * SPEIZ_MAX_BLOCK_SIZE;
  expect_refused(SPEIZ_ERROR_USAGE);
  flash.block_size = SPEIZ_MAX_BLOCK_SIZE;
  TEST_ASSERT_EQUAL_INT(0, speiz_open(&history, &config));
}

static void test_flash_with_other_settings_is_left_alone_until_it_is_erased(void) {
  config.save_after_samples = 1;
  open_history();
  add(TEMPERATURE, 1, 20);
  flash.prog_size = 8;
  expect_refused(SPEIZ_ERROR_FORMAT);
  flash.prog_size = 4;
  open_history();
  TEST_ASSERT_EQUAL_UINT32(1, list_size);

  flash.prog_size = 8;
  for (uint32_t block = 0; block < flash.block_count; block++) {
    flash.erase(flash.ctx, block);
  }
  open_history();
  TEST_ASSERT_EQUAL_UINT32(0, list_size);
  add(TEMPERATURE, 2, 20);
  expect_all_saved();
}

/* A ring of three blocks. Each has room for 8 to 12 samples. */
static bool add_until_the_power_fails(uint32_t units) {
  new_chip(128, 4);
  flash.block_count = 3;
  config.save_after_samples = 4;
  open_history();
  speiz_flash_ram_tear_on_cut(&ram, units + 1);
  speiz_flash_ram_cut_power_after(&ram, units);
  for (uint32_t i = 1; i <= 60 && ram.powered; i++) {
    add(NOISE, i, noise(i));
  }
  return !ram.powered;
}

static void test_power_cut_at_every_write_only_loses_what_waits(void) {
  for (uint32_t units = 0; add_until_the_power_fails(units); units++) {
    uint32_t newest_saved = (list_size - 1) / 4 * 4; /* before the call in which it failed */
    speiz_flash_ram_power_on(&ram);
    open_history();
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(newest_saved < 16 ? newest_saved : 16, list_size);
    if (newest_saved > 0) {
      TEST_ASSERT_GREATER_OR_EQUAL_UINT32(newest_saved, (uint32_t)list[list_size - 1].time);
    }

    for (uint32_t i = 100; i < 104; i++) {
      add(NOISE, i, noise(i));
    }
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(4, count_saved(NOISE));
    TEST_ASSERT_TRUE(list[list_size - 1].saved);
  }
}

static void break_flash(void) {
  speiz_flash_ram_break_blocks(&ram, UINT32_MAX, SPEIZ_FLASH_RAM_PROG_FAILS);
}
static void repair_flash(void) {
  speiz_flash_ram_break_blocks(&ram, 0, SPEIZ_FLASH_RAM_PROG_FAILS);
}

static void test_failed_save_loses_nothing(void) {
  config.save_after_time = DAY;
  open_history();
  add(TEMPERATURE, 1, 20);
  add(DOOR, 1, 1);
  break_flash();
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, speiz_save(&history));
  add(TEMPERATURE, 2, 20);
  repair_flash();
  save();
  expect_all_saved();
}

/* One read fails at a time, so some series can be saved and others not. */
static void test_save_only_returns_0_if_everything_is_saved(void) {
  bool read_failed = true;
  for (uint32_t reads = 0; read_failed; reads++) {
    setUp();
    config.save_after_time = DAY;
    open_history();
    for (uint32_t series = 0; series < 5; series++) {
      add(series, 1, noise(series));
    }
    speiz_flash_ram_fail_read_after(&ram, reads);
    int result = speiz_save(&history);
    read_failed = !ram.read_error_armed;
    ram.read_error_armed = false;
    if (result == 0) {
      expect_all_saved();
    }
    save();
    expect_all_saved();
  }
}

static void test_samples_are_only_refused_if_there_is_no_room(void) {
  uint32_t i = 0;
  config.save_after_samples = 1;
  open_history();
  break_flash();
  while (try_to_add(NOISE, i, noise(i)) == 0) {
    i++;
  }
  TEST_ASSERT_GREATER_THAN_UINT32(20, i);
  for (uint32_t k = 0; k < 50; k++) {
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, try_to_add(NOISE, i, noise(i)));
  }

  repair_flash();
  for (uint32_t tries = 0; speiz_save(&history) != 0; tries++) { /* it does not try every time */
    TEST_ASSERT_LESS_THAN_UINT32(20, tries);
  }
  expect_all_saved();
}

static void test_samples_are_collected_if_opening_failed(void) {
  config.save_after_samples = 2;
  open_history();
  for (uint32_t reads = 0;; reads++) {
    speiz_flash_ram_fail_read_after(&ram, reads);
    int result = speiz_open(&history, &config);
    if (ram.read_error_armed) { /* it needs fewer reads */
      TEST_ASSERT_EQUAL_INT(0, result);
      break;
    }
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, result);
    add(TEMPERATURE, 2 * reads, 20);
    add(TEMPERATURE, 2 * reads + 1, 20);
    expect_all_saved();
  }
}

/* Otherwise a 0 would not mean that the flash works. */
static void test_save_opens_the_history_also_if_nothing_waits(void) {
  config.save_after_samples = 1;
  speiz_flash_ram_fail_read_after(&ram, 0);
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, speiz_open(&history, &config));
  speiz_flash_ram_fail_read_after(&ram, 0);
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, speiz_save(&history));
  save();
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_settings_without_a_limit_are_refused);
  RUN_TEST(test_too_little_memory_is_refused);
  RUN_TEST(test_flash_that_cannot_be_used_is_refused);
  RUN_TEST(test_flash_with_other_settings_is_left_alone_until_it_is_erased);
  RUN_TEST(test_power_cut_at_every_write_only_loses_what_waits);
  RUN_TEST(test_failed_save_loses_nothing);
  RUN_TEST(test_save_only_returns_0_if_everything_is_saved);
  RUN_TEST(test_samples_are_only_refused_if_there_is_no_room);
  RUN_TEST(test_samples_are_collected_if_opening_failed);
  RUN_TEST(test_save_opens_the_history_also_if_nothing_waits);
  return UNITY_END();
}
