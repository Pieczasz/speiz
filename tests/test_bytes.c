/* SPDX-License-Identifier: MIT */
#include "speiz_bytes.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_put_writes_the_lowest_byte_first(void) {
  uint8_t bytes[8];

  put_le32(bytes, 0x12345678u);
  const uint8_t expected32[4] = {0x78, 0x56, 0x34, 0x12};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected32, bytes, 4);

  put_le64(bytes, 0x0102030405060708ull);
  const uint8_t expected64[8] = {0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected64, bytes, 8);
}

static void test_get_reads_the_lowest_byte_first(void) {
  const uint8_t bytes[8] = {0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01};
  TEST_ASSERT_EQUAL_HEX32(0x05060708u, GET_LE32(bytes));
  TEST_ASSERT_EQUAL_HEX64(0x0102030405060708ull, get_le64(bytes));
}

static void test_largest_values_survive(void) {
  uint8_t bytes[8];
  put_le32(bytes, 0xFFFFFFFFu);
  TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, GET_LE32(bytes));
  put_le64(bytes, 0xFFFFFFFFFFFFFFFFull);
  TEST_ASSERT_EQUAL_HEX64(0xFFFFFFFFFFFFFFFFull, get_le64(bytes));
  put_le32(bytes, 0x80000000u);
  TEST_ASSERT_EQUAL_HEX32(0x80000000u, GET_LE32(bytes));
  put_le64(bytes, 0x8000000000000000ull);
  TEST_ASSERT_EQUAL_HEX64(0x8000000000000000ull, get_le64(bytes));
}

static void test_works_at_an_odd_address_and_touches_nothing_else(void) {
  uint8_t bytes[11];
  memset(bytes, 0xAA, sizeof bytes);

  put_le64(bytes + 1, 0x1122334455667788ull);
  TEST_ASSERT_EQUAL_HEX64(0x1122334455667788ull, get_le64(bytes + 1));
  TEST_ASSERT_EQUAL_HEX8(0xAA, bytes[0]);
  TEST_ASSERT_EQUAL_HEX8(0xAA, bytes[9]);
  TEST_ASSERT_EQUAL_HEX8(0xAA, bytes[10]);
}

static void check_varint(uint64_t number, const uint8_t *expected, uint32_t size) {
  uint8_t bytes[12];
  uint64_t found;
  memset(bytes, 0xAA, sizeof bytes);

  TEST_ASSERT_EQUAL_PTR(bytes + 11 - size, speiz_put_varint_before(bytes + 11, number));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, bytes + 11 - size, size);
  TEST_ASSERT_EACH_EQUAL_HEX8(0xAA, bytes, 11 - size);
  TEST_ASSERT_EQUAL_HEX8(0xAA, bytes[11]);

  TEST_ASSERT_EQUAL_PTR(bytes + 11, speiz_get_varint(bytes + 11 - size, 10, &found));
  TEST_ASSERT_EQUAL_HEX64(number, found);
}

static void test_varint_has_the_highest_bits_first(void) {
  check_varint(0, (const uint8_t[]){0x00}, 1);
  check_varint(127, (const uint8_t[]){0x7F}, 1);
  check_varint(128, (const uint8_t[]){0x81, 0x00}, 2);
  check_varint(300, (const uint8_t[]){0x82, 0x2C}, 2);
  check_varint(16384, (const uint8_t[]){0x81, 0x80, 0x00}, 3);
  check_varint(UINT64_MAX,
               (const uint8_t[]){0x81, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F}, 10);
}

static void test_varint_never_takes_more_than_the_largest_size(void) {
  const uint8_t erased[3] = {0xFF, 0xFF, 0xFF};
  uint64_t number;
  TEST_ASSERT_EQUAL_PTR(erased + 2, speiz_get_varint(erased, 2, &number));
  TEST_ASSERT_EQUAL_HEX64(0x3FFF, number);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_put_writes_the_lowest_byte_first);
  RUN_TEST(test_get_reads_the_lowest_byte_first);
  RUN_TEST(test_largest_values_survive);
  RUN_TEST(test_works_at_an_odd_address_and_touches_nothing_else);
  RUN_TEST(test_varint_has_the_highest_bits_first);
  RUN_TEST(test_varint_never_takes_more_than_the_largest_size);
  return UNITY_END();
}
