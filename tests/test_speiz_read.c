/* SPDX-License-Identifier: MIT */
/* What speiz.h promises about speiz_read. */
#include "speiz_helpers.h"

#include <string.h>

static speiz_sample_t samples[50];
static uint64_t ids[50];

void setUp(void) { new_chip(BLOCK_SIZE, 4); }
void tearDown(void) {}

static int read_after(uint64_t id, uint32_t max_samples) {
  memset(samples, 0xA5, sizeof samples);
  return speiz_read(&history, id, samples, max_samples);
}

static void test_sample_comes_back_with_all_its_fields(void) {
  config.save_after_samples = 1;
  open_history();
  add(DOOR, 1700000000, -5);
  TEST_ASSERT_EQUAL_INT(1, read_after(0, 50));
  TEST_ASSERT_TRUE(samples[0].id > 0);
  TEST_ASSERT_EQUAL_UINT64(1700000000, samples[0].time);
  TEST_ASSERT_EQUAL_INT32(-5, samples[0].value);
  TEST_ASSERT_EQUAL_UINT32(DOOR, samples[0].series);
  TEST_ASSERT_EQUAL_UINT32(1, samples[0].boot);
  TEST_ASSERT_EQUAL_INT(0, read_after(samples[0].id, 50));
}

/* So the server only has to remember one number. */
static void test_reading_goes_on_behind_every_id(void) {
  config.save_after_samples = 7;
  open_history();
  for (uint32_t i = 0; i < 20; i++) {
    add(TEMPERATURE, i, 20);
    add(NOISE, i, noise(i));
  }
  save();
  TEST_ASSERT_EQUAL_INT(40, read_after(0, 50));
  for (uint32_t i = 0; i < 40; i++) {
    ids[i] = samples[i].id;
  }

  for (uint32_t i = 0; i < 40; i++) {
    for (uint32_t max_samples = 1; max_samples <= 40; max_samples++) {
      uint32_t left = 39 - i;
      uint32_t expected = left < max_samples ? left : max_samples;
      TEST_ASSERT_EQUAL_INT((int)expected, read_after(ids[i], max_samples));
      TEST_ASSERT_TRUE(expected == 0 || samples[expected - 1].id == ids[i + expected]);
      TEST_ASSERT_EACH_EQUAL_HEX8(0xA5, &samples[expected], sizeof samples[0]);
    }
  }
}

static void test_reading_goes_on_with_the_oldest_sample_if_the_next_one_is_gone(void) {
  uint64_t last_id = 0;
  uint64_t last_time = 0;
  config.save_after_samples = 1;
  open_history();
  for (uint32_t i = 1; i <= 250; i++) {
    add(NOISE, i, noise(i));
    if (i % 3 != 0) { /* it does not read as fast as new samples come */
      TEST_ASSERT_EQUAL_INT(1, read_after(0, 1));
      uint64_t oldest = samples[0].time;
      TEST_ASSERT_EQUAL_INT(1, read_after(last_id, 1));
      TEST_ASSERT_EQUAL_UINT64(oldest > last_time ? oldest : last_time + 1, samples[0].time);
      last_id = samples[0].id;
      last_time = samples[0].time;
    }
  }
  TEST_ASSERT_GREATER_THAN_UINT32(BLOCK_COUNT, ram.erase_calls);
}

static void test_every_other_number_is_a_valid_id_too(void) {
  config.save_after_samples = 1;
  open_history();
  for (uint32_t i = 0; i < 100; i++) {
    add(NOISE, i, noise(i));
  }
  int count = read_after(0, 50);
  uint64_t oldest = samples[0].id;
  uint64_t newest = samples[count - 1].id;
  TEST_ASSERT_LESS_THAN_INT(50, count);

  for (uint32_t i = 0; i < 2000; i++) {
    uint64_t after =
        (uint32_t)noise(i) % (3 * newest >> 32) << 32 | (uint32_t)noise(i + 7) >> i % 32;
    count = read_after(after, 1);
    if (after >> 32 > newest >> 32) { /* from another flash, or from before it was erased */
      TEST_ASSERT_EQUAL_INT(1, count);
      TEST_ASSERT_EQUAL_UINT64(oldest, samples[0].id);
    } else {
      TEST_ASSERT_EQUAL_INT(after < newest, count);
      TEST_ASSERT_TRUE(count == 0 || samples[0].id > after);
    }
  }
}

static void test_boot_number_goes_up_after_every_restart(void) {
  config.save_after_samples = 3;
  for (uint32_t boot = 1; boot <= 5; boot++) {
    open_history();
    add(TEMPERATURE, 1, 20);
    save();
    add(TEMPERATURE, 2, 20);
    save();
  }
  TEST_ASSERT_EQUAL_INT(10, read_after(0, 50));
  for (uint32_t i = 0; i < 10; i++) {
    TEST_ASSERT_EQUAL_UINT32(1 + i / 2, samples[i].boot);
    TEST_ASSERT_TRUE(i == 0 || samples[i].id > samples[i - 1].id);
  }
}

static void test_only_reading_needs_no_memory_and_never_writes(void) {
  config.save_after_samples = 1;
  open_history();
  for (uint32_t i = 0; i < 10; i++) {
    add(TEMPERATURE, i, 20);
  }
  flash.prog = NULL;
  flash.erase = NULL;
  config = (speiz_config_t){.flash = &flash};
  open_history();
  expect_all_saved();
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_USAGE, speiz_add(&history, TEMPERATURE, 1, 20));
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_USAGE, speiz_save(&history));
  expect_all_saved();
}

static void test_reading_behind_an_id_needs_few_reads(void) {
  config.save_after_samples = 1;
  open_history();
  for (uint32_t i = 0; i < 40; i++) {
    add(NOISE, i, noise(i));
  }
  int count = read_after(0, 50);
  TEST_ASSERT_GREATER_THAN_INT(20, count);
  for (int i = 0; i < count; i++) {
    ids[i] = samples[i].id;
  }
  for (int i = 0; i + 1 < count; i++) {
    speiz_flash_ram_fail_read_after(&ram, 1000);
    TEST_ASSERT_EQUAL_INT(1, read_after(ids[i], 1));
    TEST_ASSERT_LESS_THAN_UINT32(40, 1000 - ram.reads_until_error);
  }
}

static speiz_sample_t right[48];
static int (*ram_read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);

/* Afterwards `right` has all samples that are saved. */
static void fill_flash(int count) {
  setUp();
  ram_read = flash.read;
  config.save_after_samples = 8;
  open_history();
  for (uint32_t i = 0; list_size < (uint32_t)count; i++) {
    add(TEMPERATURE + i % 2 * 2, i, noise(i));
  }
  save();
  TEST_ASSERT_EQUAL_INT(count, read_after(0, 50));
  memcpy(right, samples, sizeof right);
}

static void expect_same_result(int count) {
  TEST_ASSERT_EQUAL_INT(count, read_after(0, 50));
  TEST_ASSERT_EQUAL_MEMORY(right, samples, (size_t)count * sizeof right[0]);
}

static void test_one_read_error_does_not_change_the_result(void) {
  for (int count = 1; count <= 48; count += 47) {
    fill_flash(count);
    for (uint32_t reads = 0; !ram.read_error_armed; reads++) {
      speiz_flash_ram_fail_read_after(&ram, reads);
      expect_same_result(count);
    }
  }
}

static uint32_t reads_until_damage;

/* One wrong bit, like after noise on a wire. */
static int read_damaged(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  int result = ram_read(ctx, block, off, buf, len);
  if (reads_until_damage-- == 0) {
    uint32_t bit = (uint32_t)noise(block + off) % (8 * len);
    ((uint8_t *)buf)[bit / 8] ^= (uint8_t)(1u << bit % 8);
  }
  return result;
}

static void test_one_damaged_read_does_not_change_the_result(void) {
  for (int count = 1; count <= 48; count += 47) {
    bool was_damaged = true;
    fill_flash(count);
    flash.read = read_damaged;
    for (uint32_t reads = 0; was_damaged; reads++) {
      reads_until_damage = reads;
      expect_same_result(count);
      was_damaged = reads_until_damage > reads;
    }
  }
}

static int fail_behind_100_bytes(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  return off + len > 100 ? 1 : ram_read(ctx, block, off, buf, len);
}

static void test_samples_in_front_of_an_error_can_be_read(void) {
  fill_flash(48);
  flash.read = fail_behind_100_bytes;
  int count = read_after(0, 50);
  TEST_ASSERT_GREATER_THAN_INT(0, count);
  TEST_ASSERT_EQUAL_MEMORY(right, samples, (size_t)count * sizeof right[0]);
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, read_after(samples[count - 1].id, 50));
}

/* The samples are decoded from parts of 8 bytes, everything else is read in other sizes. */
static int fail_for_samples(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  return len == 8 ? 1 : ram_read(ctx, block, off, buf, len);
}

static int damage_all_samples(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  int result = ram_read(ctx, block, off, buf, len);
  if (len == 8) {
    ((uint8_t *)buf)[1] = (uint8_t)noise(reads_until_damage++);
  }
  return result;
}

static void test_samples_that_cannot_be_read_are_an_error(void) {
  fill_flash(48);
  flash.read = fail_for_samples;
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, read_after(0, 50));
  flash.read = damage_all_samples; /* different every time */
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, read_after(0, 50));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_sample_comes_back_with_all_its_fields);
  RUN_TEST(test_reading_goes_on_behind_every_id);
  RUN_TEST(test_reading_goes_on_with_the_oldest_sample_if_the_next_one_is_gone);
  RUN_TEST(test_every_other_number_is_a_valid_id_too);
  RUN_TEST(test_boot_number_goes_up_after_every_restart);
  RUN_TEST(test_only_reading_needs_no_memory_and_never_writes);
  RUN_TEST(test_reading_behind_an_id_needs_few_reads);
  RUN_TEST(test_one_read_error_does_not_change_the_result);
  RUN_TEST(test_one_damaged_read_does_not_change_the_result);
  RUN_TEST(test_samples_in_front_of_an_error_can_be_read);
  RUN_TEST(test_samples_that_cannot_be_read_are_an_error);
  return UNITY_END();
}
