/* SPDX-License-Identifier: MIT */
#include "speiz_block.h"
#include "speiz_bytes.h"
#include "speiz_crc32c.h"
#include "unity.h"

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
    .schema_hash = 0xA1B2C3D4u,
};

void setUp(void) { result = 0; }
void tearDown(void) {}

static void write_example(void) {
  TEST_ASSERT_EQUAL_INT(0, speiz_block_header_write(&FLASH, 3, &EXAMPLE));
}

static speiz_block_state_t read_state(void) {
  speiz_block_header_t header;
  return speiz_block_header_read(&FLASH, 3, &header);
}

static void test_every_field_is_written_at_its_offset(void) {
  memset(bytes, 0xAA, sizeof bytes);
  write_example();

  const uint8_t expected[28] = {
      'S',  'P',  'E',  'Z',                          /* magic */
      0x00, 0x02,                                     /* major, minor */
      0x6C, 0x00,                                     /* 2^3 and 2^12 bytes, reserved */
      0x44, 0x33, 0x22, 0x11,                         /* block_seq, lowest byte first */
      0x88, 0x77, 0x66, 0x55,                         /* boot_id */
      0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, /* first_time */
      0xD4, 0xC3, 0xB2, 0xA1,                         /* schema_hash */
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
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_VALID, speiz_block_header_read(&FLASH, 3, &header));
  TEST_ASSERT_EQUAL_HEX32(EXAMPLE.block_seq, header.block_seq);
  TEST_ASSERT_EQUAL_HEX32(EXAMPLE.boot_id, header.boot_id);
  TEST_ASSERT_EQUAL_HEX64(EXAMPLE.first_time, header.first_time);
  TEST_ASSERT_EQUAL_HEX32(EXAMPLE.schema_hash, header.schema_hash);
  TEST_ASSERT_EQUAL_HEX32(GET_LE32(bytes + 28), header.crc);
}

static void test_read_rejects_erased_flash(void) {
  memset(bytes, 0xFF, sizeof bytes);
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_NONE, read_state());
}

static void test_read_rejects_zeroed_flash(void) {
  memset(bytes, 0, sizeof bytes);
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_NONE, read_state());
}

static void test_read_rejects_every_single_flipped_bit(void) {
  write_example();
  for (unsigned bit = 0; bit < SPEIZ_BLOCK_HEADER_SIZE * 8; bit++) {
    bytes[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_NONE, read_state());
    bytes[bit / 8] ^= (uint8_t)(1u << (bit % 8));
  }
}

static void test_read_rejects_other_data_with_a_correct_checksum(void) {
  for (uint32_t i = 0; i < 4; i++) {
    write_example();
    bytes[i]++;
    put_le32(bytes + 28, speiz_crc32c(0, bytes, 28));
    TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_NONE, read_state());
  }
}

static void test_read_reports_another_major_version(void) {
  write_example();
  bytes[4] = SPEIZ_FORMAT_MAJOR + 1;
  put_le32(bytes + 28, speiz_crc32c(0, bytes, 28));
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_UNSUPPORTED, read_state());
}

static void test_read_accepts_another_minor_version(void) {
  write_example();
  bytes[5] = SPEIZ_FORMAT_MINOR + 1;
  put_le32(bytes + 28, speiz_crc32c(0, bytes, 28));
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_VALID, read_state());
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
      speiz_block_state_t state = speiz_block_header_read(&other, 3, &header);
      bool same = block_size == FLASH.block_size && prog_size == FLASH.prog_size;
      TEST_ASSERT_EQUAL_INT(same ? SPEIZ_BLOCK_VALID : SPEIZ_BLOCK_OTHER_SETTINGS, state);
      valid += same;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(1, valid);
}

static void test_errors_of_the_flash_are_reported(void) {
  result = -1;
  TEST_ASSERT_EQUAL_INT(-1, speiz_block_header_write(&FLASH, 3, &EXAMPLE));
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_READ_ERROR, read_state());
}

static void test_only_a_valid_block_changes_the_header(void) {
  speiz_block_header_t header = {.block_seq = 1, .boot_id = 2, .first_time = 3, .crc = 4};
  const speiz_block_header_t before = header;

  write_example();
  bytes[9] ^= 1;
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_NONE, speiz_block_header_read(&FLASH, 3, &header));
  TEST_ASSERT_EQUAL_MEMORY(&before, &header, sizeof header);
}

static void test_seq_newer_in_the_ordinary_case(void) {
  TEST_ASSERT_TRUE(speiz_block_seq_newer(2, 1));
  TEST_ASSERT_FALSE(speiz_block_seq_newer(1, 2));
  TEST_ASSERT_TRUE(speiz_block_seq_newer(1000, 3));
}

static void test_seq_newer_means_less_than_half_the_range_ahead(void) {
  TEST_ASSERT_TRUE(speiz_block_seq_newer(0x7FFFFFFFu, 0));
  TEST_ASSERT_FALSE(speiz_block_seq_newer(0x80000000u, 0));
}

static void test_seq_equal_numbers_are_not_newer(void) {
  TEST_ASSERT_FALSE(speiz_block_seq_newer(7, 7));
  TEST_ASSERT_FALSE(speiz_block_seq_newer(0, 0));
}

static void test_seq_newer_across_the_wrap(void) {
  TEST_ASSERT_TRUE(speiz_block_seq_newer(0, 0xFFFFFFFFu));
  TEST_ASSERT_FALSE(speiz_block_seq_newer(0xFFFFFFFFu, 0));
  TEST_ASSERT_TRUE(speiz_block_seq_newer(5, 0xFFFFFFF0u));
  TEST_ASSERT_FALSE(speiz_block_seq_newer(0xFFFFFFF0u, 5));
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
  RUN_TEST(test_read_reports_another_major_version);
  RUN_TEST(test_read_accepts_another_minor_version);
  RUN_TEST(test_read_notices_every_other_size);
  RUN_TEST(test_errors_of_the_flash_are_reported);
  RUN_TEST(test_only_a_valid_block_changes_the_header);
  RUN_TEST(test_seq_newer_in_the_ordinary_case);
  RUN_TEST(test_seq_newer_means_less_than_half_the_range_ahead);
  RUN_TEST(test_seq_equal_numbers_are_not_newer);
  RUN_TEST(test_seq_newer_across_the_wrap);
  return UNITY_END();
}
