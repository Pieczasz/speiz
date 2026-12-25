/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_flash.h"
#include "unity.h"

#include <string.h>

#define BLOCK_SIZE 128u

static uint8_t memory[BLOCK_SIZE * 2];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;

void setUp(void) { speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, 2, 1); }
void tearDown(void) {}

static void test_parts_are_never_larger_than_what_is_left(void) {
  for (uint32_t i = 0; i < BLOCK_SIZE; i++) {
    memory[BLOCK_SIZE + i] = (uint8_t)i;
  }
  for (uint32_t end = 5; end <= BLOCK_SIZE; end++) {
    uint8_t part[SPEIZ_FLASH_PART_SIZE + 1];
    uint32_t expected = end - 5 < SPEIZ_FLASH_PART_SIZE ? end - 5 : SPEIZ_FLASH_PART_SIZE;
    memset(part, 0xAA, sizeof part);

    TEST_ASSERT_EQUAL_INT(expected, speiz_flash_read_part(&flash, 1, 5, end, part));
    for (uint32_t i = 0; i < sizeof part; i++) {
      TEST_ASSERT_EQUAL_HEX8(i < expected ? 5 + i : 0xAA, part[i]);
    }
  }
}

static void test_end_is_behind_the_last_byte_that_is_not_erased(void) {
  uint32_t end;
  for (uint32_t used = 0; used < BLOCK_SIZE; used++) {
    setUp();
    memory[BLOCK_SIZE] = 0;
    memory[BLOCK_SIZE + used] = 0xFE;
    for (uint32_t off = 0; off <= BLOCK_SIZE; off++) {
      TEST_ASSERT_EQUAL_INT(0, speiz_flash_find_end(&flash, 1, off, &end));
      TEST_ASSERT_EQUAL_UINT32(off > used ? off : used + 1, end);
    }
    TEST_ASSERT_EQUAL_INT(0, speiz_flash_find_end(&flash, 0, 0, &end));
    TEST_ASSERT_EQUAL_UINT32(0, end);
  }
}

static void test_read_errors_are_reported(void) {
  uint8_t part[SPEIZ_FLASH_PART_SIZE];
  uint32_t end;

  speiz_flash_ram_fail_read_after(&ram, 0);
  TEST_ASSERT_EQUAL_INT(0, speiz_flash_read_part(&flash, 1, 7, 7, part));
  TEST_ASSERT_EQUAL_INT(-1, speiz_flash_read_part(&flash, 1, 7, 8, part));
  for (uint32_t reads = 0; reads < BLOCK_SIZE / SPEIZ_FLASH_PART_SIZE; reads++) {
    speiz_flash_ram_fail_read_after(&ram, reads);
    TEST_ASSERT_EQUAL_INT(-1, speiz_flash_find_end(&flash, 1, 0, &end));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_parts_are_never_larger_than_what_is_left);
  RUN_TEST(test_end_is_behind_the_last_byte_that_is_not_erased);
  RUN_TEST(test_read_errors_are_reported);
  return UNITY_END();
}
