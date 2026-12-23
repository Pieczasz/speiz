/* SPDX-License-Identifier: MIT */
#include "speiz_bytes.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_put_writes_the_lowest_byte_first(void) {
  uint8_t bytes[8];

  put_le16(bytes, 0x1234);
  TEST_ASSERT_EQUAL_HEX8(0x34, bytes[0]);
  TEST_ASSERT_EQUAL_HEX8(0x12, bytes[1]);

  put_le32(bytes, 0x12345678u);
  const uint8_t expected32[4] = {0x78, 0x56, 0x34, 0x12};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected32, bytes, 4);

  put_le64(bytes, 0x0102030405060708ull);
  const uint8_t expected64[8] = {0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected64, bytes, 8);
}

static void test_get_reads_the_lowest_byte_first(void) {
  const uint8_t bytes[8] = {0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01};
  TEST_ASSERT_EQUAL_HEX16(0x0708, get_le16(bytes));
  TEST_ASSERT_EQUAL_HEX32(0x05060708u, get_le32(bytes));
  TEST_ASSERT_EQUAL_HEX64(0x0102030405060708ull, get_le64(bytes));
}

static void test_largest_values_survive(void) {
  uint8_t bytes[8];
  put_le16(bytes, 0xFFFF);
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, get_le16(bytes));
  put_le32(bytes, 0xFFFFFFFFu);
  TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, get_le32(bytes));
  put_le64(bytes, 0xFFFFFFFFFFFFFFFFull);
  TEST_ASSERT_EQUAL_HEX64(0xFFFFFFFFFFFFFFFFull, get_le64(bytes));
  put_le32(bytes, 0x80000000u);
  TEST_ASSERT_EQUAL_HEX32(0x80000000u, get_le32(bytes));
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

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_put_writes_the_lowest_byte_first);
  RUN_TEST(test_get_reads_the_lowest_byte_first);
  RUN_TEST(test_largest_values_survive);
  RUN_TEST(test_works_at_an_odd_address_and_touches_nothing_else);
  return UNITY_END();
}
