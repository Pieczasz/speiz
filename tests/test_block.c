/* SPDX-License-Identifier: MIT */
#include "speiz_block.h"
#include "speiz_bytes.h"
#include "speiz_crc32c.h"
#include "unity.h"

#include <stdbool.h>
#include <string.h>

static uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
static int result; /* of both callbacks */

static int read_bytes(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  (void)ctx;
  TEST_ASSERT_EQUAL_UINT32(3, block);
  memcpy(buf, bytes + off, len);
  return result;
}

static int prog_bytes(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  (void)ctx;
  TEST_ASSERT_EQUAL_UINT32(0, (uintptr_t)buf % 8);
  TEST_ASSERT_EQUAL_UINT32(3, block);
  memcpy(bytes + off, buf, len);
  return result;
}

static const speiz_flash_t FLASH = {
    .block_size = 4096, .prog_size = 8, .read = read_bytes, .prog = prog_bytes};

static const speiz_block_header_t EXAMPLE = {
    .block_seq = 0x11223344u,
    .boot_id = 0x55667788u,
    .first_time = 0x0102030405060708ull,
};

void setUp(void) { result = 0; }
void tearDown(void) {}

static void write_example(void) {
  TEST_ASSERT_EQUAL_INT(0, speiz_block_header_write(&FLASH, 3, &EXAMPLE));
}

static int read_example(void) {
  speiz_block_header_t header;
  return speiz_block_header_read(&FLASH, 3, &header);
}

static void test_every_field_is_written_at_its_offset(void) {
  memset(bytes, 0xAA, sizeof bytes);
  write_example();

  const uint8_t expected[28] = {
      'S',  'P',  0x01, 0x08,                         /* magic, version, prog_size */
      0x00, 0x10, 0x00, 0x00,                         /* block_size, lowest byte first */
      0x44, 0x33, 0x22, 0x11,                         /* block_seq */
      0x88, 0x77, 0x66, 0x55,                         /* boot_id */
      0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, /* first_time */
      0x00, 0x00, 0x00, 0x00,                         /* not used */
  };
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, bytes, sizeof expected);
}

static void test_header_ends_with_the_crc_of_the_first_28_bytes(void) {
  write_example();

  uint32_t crc = speiz_crc32c(0, bytes, 28);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)crc, bytes[28]);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 8), bytes[29]);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 16), bytes[30]);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 24), bytes[31]);
}

static void test_read_gives_back_what_was_written(void) {
  speiz_block_header_t header;

  write_example();
  TEST_ASSERT_EQUAL_INT(1, speiz_block_header_read(&FLASH, 3, &header));
  TEST_ASSERT_EQUAL_HEX32(EXAMPLE.block_seq, header.block_seq);
  TEST_ASSERT_EQUAL_HEX32(EXAMPLE.boot_id, header.boot_id);
  TEST_ASSERT_EQUAL_HEX64(EXAMPLE.first_time, header.first_time);
  TEST_ASSERT_EQUAL_HEX32(GET_LE32(bytes + 28), header.crc);
}

static void test_read_rejects_erased_flash(void) {
  memset(bytes, 0xFF, sizeof bytes);
  TEST_ASSERT_EQUAL_INT(0, read_example());
}

static void test_read_rejects_zeroed_flash(void) {
  memset(bytes, 0, sizeof bytes);
  TEST_ASSERT_EQUAL_INT(0, read_example());
}

static void test_read_rejects_every_single_flipped_bit(void) {
  write_example();
  for (unsigned bit = 0; bit < SPEIZ_BLOCK_HEADER_SIZE * 8; bit++) {
    bytes[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    TEST_ASSERT_EQUAL_INT(0, read_example());
    bytes[bit / 8] ^= (uint8_t)(1u << (bit % 8));
  }
}

/* The example with another byte at `off`, and the right checksum for it. */
static void write_with_byte(uint32_t off, uint32_t byte) {
  write_example();
  bytes[off] = (uint8_t)byte;
  put_le32(bytes + 28, speiz_crc32c(0, bytes, 28));
}

static void test_read_rejects_other_data_with_a_correct_checksum(void) {
  for (uint32_t byte = 0; byte <= UINT8_MAX; byte++) {
    write_with_byte(0, byte);
    TEST_ASSERT_EQUAL_INT(byte == 'S', read_example());
    write_with_byte(1, byte);
    TEST_ASSERT_EQUAL_INT(byte == 'P', read_example());
  }
}

static void test_read_reports_every_other_version(void) {
  for (uint32_t version = 0; version <= UINT8_MAX; version++) {
    int expected = version == SPEIZ_FORMAT_VERSION ? 1 : SPEIZ_ERROR_FORMAT;
    write_with_byte(2, version);
    TEST_ASSERT_EQUAL_INT(expected, read_example());
  }
}

static void test_read_notices_every_other_size(void) {
  speiz_flash_t other = FLASH;
  uint32_t valid = 0;
  write_example();

  for (uint32_t block_size = SPEIZ_MIN_BLOCK_SIZE; block_size != 0; block_size *= 2) {
    for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
      speiz_block_header_t header;
      other.block_size = block_size;
      other.prog_size = prog_size;
      int found = speiz_block_header_read(&other, 3, &header);
      bool same = block_size == FLASH.block_size && prog_size == FLASH.prog_size;
      TEST_ASSERT_EQUAL_INT(same ? 1 : SPEIZ_ERROR_FORMAT, found);
      valid += same;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(1, valid);
}

static void test_errors_of_the_flash_are_reported(void) {
  for (result = -1; result <= 1; result += 2) {
    TEST_ASSERT_EQUAL_INT(result, speiz_block_header_write(&FLASH, 3, &EXAMPLE));
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, read_example());
  }
}

static void test_only_a_valid_block_changes_the_header(void) {
  speiz_block_header_t header = {.block_seq = 1, .boot_id = 2, .first_time = 3, .crc = 4};
  const speiz_block_header_t before = header;

  write_example();
  bytes[9] ^= 1;
  TEST_ASSERT_EQUAL_INT(0, speiz_block_header_read(&FLASH, 3, &header));
  TEST_ASSERT_EQUAL_MEMORY(&before, &header, sizeof header);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_every_field_is_written_at_its_offset);
  RUN_TEST(test_header_ends_with_the_crc_of_the_first_28_bytes);
  RUN_TEST(test_read_gives_back_what_was_written);
  RUN_TEST(test_read_rejects_erased_flash);
  RUN_TEST(test_read_rejects_zeroed_flash);
  RUN_TEST(test_read_rejects_every_single_flipped_bit);
  RUN_TEST(test_read_rejects_other_data_with_a_correct_checksum);
  RUN_TEST(test_read_reports_every_other_version);
  RUN_TEST(test_read_notices_every_other_size);
  RUN_TEST(test_errors_of_the_flash_are_reported);
  RUN_TEST(test_only_a_valid_block_changes_the_header);
  return UNITY_END();
}
