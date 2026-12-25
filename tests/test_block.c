/* SPDX-License-Identifier: MIT */
#include "speiz_block.h"
#include "speiz_bytes.h"
#include "speiz_crc32c.h"
#include "unity.h"

#include <string.h>

static const speiz_block_header_t EXAMPLE = {
    .block_seq = 0x11223344u,
    .boot_id = 0x55667788u,
    .first_time = 0x0102030405060708ull,
    .schema_hash = 0xA1B2C3D4u,
};

void setUp(void) {}
void tearDown(void) {}

static void test_encode_writes_every_field_at_its_offset(void) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  memset(bytes, 0xAA, sizeof bytes);
  speiz_block_header_encode(&EXAMPLE, bytes);

  const uint8_t expected[28] = {
      'S',  'P',  'E',  'Z',                          /* magic */
      0x00, 0x02,                                     /* major, minor */
      0x00, 0x00,                                     /* reserved */
      0x44, 0x33, 0x22, 0x11,                         /* block_seq, lowest byte first */
      0x88, 0x77, 0x66, 0x55,                         /* boot_id */
      0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, /* first_time */
      0xD4, 0xC3, 0xB2, 0xA1,                         /* schema_hash */
  };
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, bytes, sizeof expected);
}

static void test_encode_ends_with_the_crc_of_the_first_28_bytes(void) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_encode(&EXAMPLE, bytes);

  uint32_t crc = speiz_crc32c(0, bytes, 28);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)crc, bytes[28]);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 8), bytes[29]);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 16), bytes[30]);
  TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 24), bytes[31]);
}

static void test_decode_gives_back_what_was_encoded(void) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_t decoded;
  memset(&decoded, 0, sizeof decoded);

  speiz_block_header_encode(&EXAMPLE, bytes);
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_VALID, speiz_block_header_decode(bytes, &decoded));
  TEST_ASSERT_EQUAL_HEX32(EXAMPLE.block_seq, decoded.block_seq);
  TEST_ASSERT_EQUAL_HEX32(EXAMPLE.boot_id, decoded.boot_id);
  TEST_ASSERT_EQUAL_HEX64(EXAMPLE.first_time, decoded.first_time);
  TEST_ASSERT_EQUAL_HEX32(EXAMPLE.schema_hash, decoded.schema_hash);
  TEST_ASSERT_EQUAL_HEX32(get_le32(bytes + 28), decoded.crc);
}

static void test_decode_rejects_erased_flash(void) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_t decoded;
  memset(bytes, 0xFF, sizeof bytes);
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_NONE, speiz_block_header_decode(bytes, &decoded));
}

static void test_decode_rejects_zeroed_flash(void) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE] = {0};
  speiz_block_header_t decoded;
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_NONE, speiz_block_header_decode(bytes, &decoded));
}

static void test_decode_rejects_every_single_flipped_bit(void) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_t decoded;
  speiz_block_header_encode(&EXAMPLE, bytes);

  for (unsigned bit = 0; bit < SPEIZ_BLOCK_HEADER_SIZE * 8; bit++) {
    bytes[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_NONE, speiz_block_header_decode(bytes, &decoded));
    bytes[bit / 8] ^= (uint8_t)(1u << (bit % 8));
  }
}

static void test_decode_reports_another_major_version(void) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_t decoded;
  speiz_block_header_encode(&EXAMPLE, bytes);

  bytes[4] = SPEIZ_FORMAT_MAJOR + 1;
  put_le32(bytes + 28, speiz_crc32c(0, bytes, 28));

  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_UNSUPPORTED, speiz_block_header_decode(bytes, &decoded));
}

static void test_decode_accepts_another_minor_version(void) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];
  speiz_block_header_t decoded;
  speiz_block_header_encode(&EXAMPLE, bytes);

  bytes[5] = SPEIZ_FORMAT_MINOR + 1;
  put_le32(bytes + 28, speiz_crc32c(0, bytes, 28));

  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_VALID, speiz_block_header_decode(bytes, &decoded));
}

static void test_seq_newer_in_the_ordinary_case(void) {
  TEST_ASSERT_TRUE(speiz_block_seq_newer(2, 1));
  TEST_ASSERT_FALSE(speiz_block_seq_newer(1, 2));
  TEST_ASSERT_TRUE(speiz_block_seq_newer(1000, 3));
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
  RUN_TEST(test_encode_writes_every_field_at_its_offset);
  RUN_TEST(test_encode_ends_with_the_crc_of_the_first_28_bytes);
  RUN_TEST(test_decode_gives_back_what_was_encoded);
  RUN_TEST(test_decode_rejects_erased_flash);
  RUN_TEST(test_decode_rejects_zeroed_flash);
  RUN_TEST(test_decode_rejects_every_single_flipped_bit);
  RUN_TEST(test_decode_reports_another_major_version);
  RUN_TEST(test_decode_accepts_another_minor_version);
  RUN_TEST(test_seq_newer_in_the_ordinary_case);
  RUN_TEST(test_seq_equal_numbers_are_not_newer);
  RUN_TEST(test_seq_newer_across_the_wrap);
  return UNITY_END();
}
