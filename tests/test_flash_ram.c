/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "unity.h"

#include <string.h>

#define BLOCK_SIZE 256u
#define BLOCK_COUNT 4u

static uint8_t memory[BLOCK_SIZE * BLOCK_COUNT];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;

void setUp(void) { speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, 1); }
void tearDown(void) {}

static bool block_is_erased(uint32_t block) {
  uint8_t content[BLOCK_SIZE], erased[BLOCK_SIZE];
  memset(erased, 0xFF, sizeof erased);
  TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, block, 0, content, BLOCK_SIZE));
  return memcmp(content, erased, BLOCK_SIZE) == 0;
}

static void test_init_copies_the_shape_into_the_contract(void) {
  TEST_ASSERT_EQUAL_UINT32(BLOCK_SIZE, flash.block_size);
  TEST_ASSERT_EQUAL_UINT32(BLOCK_COUNT, flash.block_count);
  TEST_ASSERT_EQUAL_UINT16(1, flash.prog_size);
}

static void test_new_chip_is_erased(void) {
  for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
    TEST_ASSERT_TRUE(block_is_erased(block));
  }
}

static void test_programmed_data_reads_back(void) {
  const uint8_t written[4] = {0x12, 0x34, 0x56, 0x78};
  uint8_t read_back[4];

  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 1, 100, written, sizeof written));
  TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, 1, 100, read_back, sizeof read_back));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(written, read_back, sizeof written);
}

static void test_programming_can_only_clear_bits(void) {
  const uint8_t first = 0xF0, second = 0x0F;
  uint8_t result;

  flash.prog(flash.ctx, 0, 0, &first, 1);
  flash.prog(flash.ctx, 0, 0, &second, 1);
  flash.read(flash.ctx, 0, 0, &result, 1);
  TEST_ASSERT_EQUAL_HEX8(0x00, result);
}

static void test_programming_touches_only_its_own_bytes(void) {
  const uint8_t data[2] = {0x00, 0x00};
  uint8_t around[4];

  flash.prog(flash.ctx, 2, 1, data, sizeof data);
  flash.read(flash.ctx, 2, 0, around, sizeof around);
  TEST_ASSERT_EQUAL_HEX8(0xFF, around[0]);
  TEST_ASSERT_EQUAL_HEX8(0x00, around[1]);
  TEST_ASSERT_EQUAL_HEX8(0x00, around[2]);
  TEST_ASSERT_EQUAL_HEX8(0xFF, around[3]);
  TEST_ASSERT_TRUE(block_is_erased(1));
  TEST_ASSERT_TRUE(block_is_erased(3));
}

static void test_erase_restores_one_whole_block_and_no_other(void) {
  const uint8_t zero = 0x00;
  uint8_t in_block_2;

  flash.prog(flash.ctx, 1, 0, &zero, 1);
  flash.prog(flash.ctx, 1, BLOCK_SIZE - 1, &zero, 1);
  flash.prog(flash.ctx, 2, 0, &zero, 1);

  TEST_ASSERT_EQUAL_INT(0, flash.erase(flash.ctx, 1));
  TEST_ASSERT_TRUE(block_is_erased(1));
  flash.read(flash.ctx, 2, 0, &in_block_2, 1);
  TEST_ASSERT_EQUAL_HEX8(0x00, in_block_2);
}

static void test_a_block_that_does_not_exist_is_refused(void) {
  uint8_t byte = 0;
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.read(flash.ctx, BLOCK_COUNT, 0, &byte, 1));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, BLOCK_COUNT, 0, &byte, 1));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.erase(flash.ctx, BLOCK_COUNT));
}

static void test_reaching_past_the_end_of_a_block_is_refused(void) {
  uint8_t bytes[2] = {0, 0};
  TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, 0, BLOCK_SIZE - 2, bytes, 2));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.read(flash.ctx, 0, BLOCK_SIZE - 1, bytes, 2));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 0, BLOCK_SIZE - 1, bytes, 2));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.read(flash.ctx, 0, 0xFFFFFFFFu, bytes, 2));
  TEST_ASSERT_TRUE(block_is_erased(0));
  TEST_ASSERT_TRUE(block_is_erased(1));
}

static void test_writes_must_be_whole_program_units(void) {
  const uint8_t data[8] = {0};
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, 4);

  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 0, 8, data, 4));
  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 0, 16, data, 8));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 0, 30, data, 4));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 0, 32, data, 3));
}

static void test_counters_count_the_work_done(void) {
  const uint8_t data[8] = {0};
  uint8_t byte;

  TEST_ASSERT_EQUAL_UINT32(0, ram.prog_calls);
  TEST_ASSERT_EQUAL_UINT32(0, ram.erase_calls);

  flash.prog(flash.ctx, 0, 0, data, 8);
  flash.prog(flash.ctx, 0, 8, data, 2);
  flash.erase(flash.ctx, 3);
  flash.read(flash.ctx, 0, 0, &byte, 1);
  flash.prog(flash.ctx, BLOCK_COUNT, 0, data, 1);

  TEST_ASSERT_EQUAL_UINT32(2, ram.prog_calls);
  TEST_ASSERT_EQUAL_UINT32(10, ram.prog_bytes);
  TEST_ASSERT_EQUAL_UINT32(1, ram.erase_calls);
}

static void test_strict_mode_refuses_a_second_write_to_the_same_unit(void) {
  const uint8_t first[4] = {0x12, 0x34, 0x56, 0x78};
  const uint8_t second[4] = {0x00, 0x00, 0x00, 0x00};
  uint8_t stored[4];
  ram.strict = true;

  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 0, 0, first, 4));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 0, 0, second, 4));
  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 0, 4, second, 4));

  flash.read(flash.ctx, 0, 0, stored, 4);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(first, stored, 4);

  TEST_ASSERT_EQUAL_INT(0, flash.erase(flash.ctx, 0));
  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 0, 0, second, 4));
}

static void test_power_cut_stops_a_write_in_the_middle(void) {
  const uint8_t data[16] = {0};
  uint8_t stored[16];
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, 4);

  speiz_flash_ram_cut_power_after(&ram, 3);
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 1, 0, data, sizeof data));

  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.read(flash.ctx, 1, 0, stored, sizeof stored));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 1, 32, data, 4));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.erase(flash.ctx, 1));

  speiz_flash_ram_power_on(&ram);
  TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, 1, 0, stored, sizeof stored));
  for (int i = 0; i < 12; i++) {
    TEST_ASSERT_EQUAL_HEX8(0x00, stored[i]);
  }
  for (int i = 12; i < 16; i++) {
    TEST_ASSERT_EQUAL_HEX8(0xFF, stored[i]);
  }

  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 1, 12, data, 4));
}

static void test_power_cut_counts_across_several_writes(void) {
  const uint8_t data[4] = {0};

  speiz_flash_ram_cut_power_after(&ram, 6);
  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 0, 0, data, 4));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 0, 4, data, 4));
  TEST_ASSERT_EQUAL_UINT32(6, ram.prog_bytes);
}

static void test_power_cut_during_an_erase_leaves_the_block_as_it_was(void) {
  const uint8_t zero = 0x00;
  uint8_t stored;

  flash.prog(flash.ctx, 2, 0, &zero, 1);
  speiz_flash_ram_cut_power_after(&ram, 0);
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.erase(flash.ctx, 2));

  speiz_flash_ram_power_on(&ram);
  flash.read(flash.ctx, 2, 0, &stored, 1);
  TEST_ASSERT_EQUAL_HEX8(0x00, stored);
}

static void test_one_read_fails_after_the_given_number_of_reads(void) {
  uint8_t byte;
  speiz_flash_ram_fail_read_after(&ram, 2);
  TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, 0, 0, &byte, 1));
  TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, 0, 0, &byte, 1));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.read(flash.ctx, 0, 0, &byte, 1));
  TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, 0, 0, &byte, 1));
}

static void expect_byte(uint32_t block, uint8_t expected) {
  uint8_t byte;
  TEST_ASSERT_EQUAL_INT(0, flash.read(flash.ctx, block, 0, &byte, 1));
  TEST_ASSERT_EQUAL_HEX8(expected, byte);
}

static void test_broken_block_fails_in_the_chosen_way(void) {
  const uint8_t data = 0x50;
  flash.prog(flash.ctx, 1, 0, &data, 1);

  speiz_flash_ram_break_blocks(&ram, 1u << 1, SPEIZ_FLASH_RAM_ERASE_FAILS);
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.erase(flash.ctx, 1));
  expect_byte(1, 0x50);

  speiz_flash_ram_break_blocks(&ram, 1u << 1, SPEIZ_FLASH_RAM_ERASE_DOES_NOTHING);
  TEST_ASSERT_EQUAL_INT(0, flash.erase(flash.ctx, 1));
  expect_byte(1, 0x50);

  speiz_flash_ram_break_blocks(&ram, 1u << 1, SPEIZ_FLASH_RAM_PROG_FAILS);
  TEST_ASSERT_EQUAL_INT(0, flash.erase(flash.ctx, 1));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 1, 0, &data, 1));
  expect_byte(1, 0xFF);

  speiz_flash_ram_break_blocks(&ram, 1u << 1, SPEIZ_FLASH_RAM_PROG_STORES_A_WRONG_BIT);
  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 1, 0, &data, 1));
  expect_byte(1, 0x51);

  speiz_flash_ram_break_blocks(&ram, 1u << 1, SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START);
  TEST_ASSERT_EQUAL_INT(0, flash.erase(flash.ctx, 1));
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 1, 1, &data, 1));
  TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 1, 0, &data, 1));
  expect_byte(1, 0x50);
}

static void test_other_blocks_keep_working_next_to_a_broken_one(void) {
  const uint8_t data = 0x50;
  for (int fault = SPEIZ_FLASH_RAM_ERASE_FAILS; fault <= SPEIZ_FLASH_RAM_PROG_STORES_A_WRONG_BIT;
       fault++) {
    speiz_flash_ram_break_blocks(&ram, 1u << 1, (speiz_flash_ram_fault_t)fault);
    TEST_ASSERT_EQUAL_INT(0, flash.erase(flash.ctx, 2));
    TEST_ASSERT_EQUAL_INT(0, flash.prog(flash.ctx, 2, 0, &data, 1));
    expect_byte(2, 0x50);
  }
}

static void test_torn_write_changes_only_the_unit_in_progress(void) {
  const uint8_t data[16] = {0};
  uint8_t before[BLOCK_SIZE], after[BLOCK_SIZE];

  ram.prog_size = 8;
  memset(before, 0xFF, sizeof before);
  memset(before, 0x00, 8);
  speiz_flash_ram_tear_on_cut(&ram, 1);
  speiz_flash_ram_cut_power_after(&ram, 1);
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.prog(flash.ctx, 0, 0, data, sizeof data));
  speiz_flash_ram_power_on(&ram);

  flash.read(flash.ctx, 0, 0, after, sizeof after);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(before, after, 8);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(before + 16, after + 16, BLOCK_SIZE - 16);
  TEST_ASSERT_FALSE(memcmp(after + 8, before + 8, 8) == 0);
  TEST_ASSERT_FALSE(memcmp(after + 8, data, 8) == 0);
}

static void test_torn_erase_leaves_a_mix_of_old_and_erased_bits(void) {
  uint8_t old[BLOCK_SIZE], now[BLOCK_SIZE];

  memset(old, 0x0F, sizeof old);
  flash.prog(flash.ctx, 1, 0, old, sizeof old);
  speiz_flash_ram_tear_on_cut(&ram, 1);
  speiz_flash_ram_cut_power_after(&ram, 0);
  TEST_ASSERT_EQUAL_INT(SPEIZ_FLASH_RAM_ERROR, flash.erase(flash.ctx, 1));
  speiz_flash_ram_power_on(&ram);

  flash.read(flash.ctx, 1, 0, now, sizeof now);
  for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
    TEST_ASSERT_EQUAL_HEX8(0x0F, now[i] & 0x0F);
  }
  TEST_ASSERT_FALSE(memcmp(old, now, sizeof now) == 0);
  TEST_ASSERT_FALSE(block_is_erased(1));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_init_copies_the_shape_into_the_contract);
  RUN_TEST(test_new_chip_is_erased);
  RUN_TEST(test_programmed_data_reads_back);
  RUN_TEST(test_programming_can_only_clear_bits);
  RUN_TEST(test_programming_touches_only_its_own_bytes);
  RUN_TEST(test_erase_restores_one_whole_block_and_no_other);
  RUN_TEST(test_a_block_that_does_not_exist_is_refused);
  RUN_TEST(test_reaching_past_the_end_of_a_block_is_refused);
  RUN_TEST(test_writes_must_be_whole_program_units);
  RUN_TEST(test_counters_count_the_work_done);
  RUN_TEST(test_strict_mode_refuses_a_second_write_to_the_same_unit);
  RUN_TEST(test_power_cut_stops_a_write_in_the_middle);
  RUN_TEST(test_power_cut_counts_across_several_writes);
  RUN_TEST(test_power_cut_during_an_erase_leaves_the_block_as_it_was);
  RUN_TEST(test_torn_write_changes_only_the_unit_in_progress);
  RUN_TEST(test_torn_erase_leaves_a_mix_of_old_and_erased_bits);
  RUN_TEST(test_one_read_fails_after_the_given_number_of_reads);
  RUN_TEST(test_broken_block_fails_in_the_chosen_way);
  RUN_TEST(test_other_blocks_keep_working_next_to_a_broken_one);
  return UNITY_END();
}
