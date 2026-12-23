/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_flash.h"
#include "unity.h"

#define BLOCK_SIZE 128u
#define DATA_SIZE 70u

static uint8_t memory[BLOCK_SIZE * 2];
static uint8_t data[DATA_SIZE];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static uint32_t wrong_byte;

void setUp(void) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, 2, 1);
  for (uint32_t i = 0; i < DATA_SIZE; i++) {
    data[i] = (uint8_t)(i * 3);
  }
}
void tearDown(void) {}

static int prog_then_report_an_error(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                     uint32_t len) {
  speiz_flash_ram_t *chip = ctx;
  const uint8_t *bytes = buf;
  for (uint32_t i = 0; i < len; i++) {
    chip->mem[block * BLOCK_SIZE + off + i] = bytes[i];
  }
  return -1;
}

static int prog_with_one_wrong_byte(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                    uint32_t len) {
  prog_then_report_an_error(ctx, block, off, buf, len);
  memory[block * BLOCK_SIZE + off + wrong_byte] ^= 0x80;
  return 0;
}

static void test_correct_write_is_accepted(void) {
  for (uint32_t len = 1; len <= DATA_SIZE; len++) {
    setUp();
    TEST_ASSERT_EQUAL_INT(0, speiz_flash_write(&flash, 1, 5, data, len));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, memory + BLOCK_SIZE + 5, len);
  }
}

static void test_wrong_byte_is_noticed_anywhere(void) {
  flash.prog = prog_with_one_wrong_byte;
  for (wrong_byte = 0; wrong_byte < DATA_SIZE; wrong_byte++) {
    TEST_ASSERT_EQUAL_INT(-1, speiz_flash_write(&flash, 1, 5, data, DATA_SIZE));
  }
}

static void test_reported_error_counts_even_if_the_bytes_look_right(void) {
  flash.prog = prog_then_report_an_error;
  TEST_ASSERT_EQUAL_INT(-1, speiz_flash_write(&flash, 1, 5, data, DATA_SIZE));
}

static void test_failed_read_back_is_an_error(void) {
  for (uint32_t reads = 0; reads < (DATA_SIZE + 31) / 32; reads++) {
    setUp();
    speiz_flash_ram_fail_read_after(&ram, reads);
    TEST_ASSERT_EQUAL_INT(-1, speiz_flash_write(&flash, 1, 5, data, DATA_SIZE));
  }
}

static bool erased_from(uint32_t block, uint32_t off) {
  bool erased;
  TEST_ASSERT_EQUAL_INT(0, speiz_flash_check_erased(&flash, block, off, &erased));
  return erased;
}

static void test_every_byte_up_to_the_end_must_be_erased(void) {
  for (uint32_t used = 0; used < BLOCK_SIZE; used++) {
    setUp();
    memory[BLOCK_SIZE + used] = 0xFE;
    for (uint32_t off = 0; off <= BLOCK_SIZE; off++) {
      TEST_ASSERT_EQUAL(off > used, erased_from(1, off));
    }
    TEST_ASSERT_TRUE(erased_from(0, 0));
  }
}

static void test_read_error_is_not_mistaken_for_erased(void) {
  bool erased;
  for (uint32_t reads = 0; reads < BLOCK_SIZE / 32; reads++) {
    speiz_flash_ram_fail_read_after(&ram, reads);
    TEST_ASSERT_EQUAL_INT(-1, speiz_flash_check_erased(&flash, 1, 0, &erased));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_correct_write_is_accepted);
  RUN_TEST(test_wrong_byte_is_noticed_anywhere);
  RUN_TEST(test_reported_error_counts_even_if_the_bytes_look_right);
  RUN_TEST(test_failed_read_back_is_an_error);
  RUN_TEST(test_every_byte_up_to_the_end_must_be_erased);
  RUN_TEST(test_read_error_is_not_mistaken_for_erased);
  return UNITY_END();
}
