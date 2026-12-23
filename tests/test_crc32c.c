/* SPDX-License-Identifier: MIT */
#include "speiz_crc32c.h"
#include "unity.h"

#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static uint32_t reference_crc32c(uint32_t crc, const uint8_t *bytes, size_t len) {
  crc = ~crc;
  for (size_t i = 0; i < len; i++) {
    crc ^= bytes[i];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc & 1u) ? (crc >> 1) ^ 0x82F63B78u : crc >> 1;
    }
  }
  return ~crc;
}

static uint32_t random_state = 1;
static uint32_t next_random(void) {
  random_state = random_state * 1664525u + 1013904223u;
  return random_state >> 8;
}

static void fill_random(uint8_t *buffer, size_t len) {
  for (size_t i = 0; i < len; i++) {
    buffer[i] = (uint8_t)next_random();
  }
}

static void test_standard_check_value(void) {
  TEST_ASSERT_EQUAL_HEX32(0xE3069283u, speiz_crc32c(0, "123456789", 9));
}

static void test_empty_input_is_zero(void) {
  TEST_ASSERT_EQUAL_HEX32(0u, speiz_crc32c(0, "", 0));
  TEST_ASSERT_EQUAL_HEX32(0u, speiz_crc32c(0, NULL, 0));
}

static void test_single_byte(void) {
  TEST_ASSERT_EQUAL_HEX32(0xC1D04330u, speiz_crc32c(0, "a", 1));
}

static void test_rfc3720_vectors(void) {
  uint8_t zeros[32], ones[32], rising[32], falling[32];
  for (int i = 0; i < 32; i++) {
    zeros[i] = 0x00;
    ones[i] = 0xFF;
    rising[i] = (uint8_t)i;
    falling[i] = (uint8_t)(31 - i);
  }
  TEST_ASSERT_EQUAL_HEX32(0x8A9136AAu, speiz_crc32c(0, zeros, 32));
  TEST_ASSERT_EQUAL_HEX32(0x62A8AB43u, speiz_crc32c(0, ones, 32));
  TEST_ASSERT_EQUAL_HEX32(0x46DD794Eu, speiz_crc32c(0, rising, 32));
  TEST_ASSERT_EQUAL_HEX32(0x113FDB5Cu, speiz_crc32c(0, falling, 32));
}

static void test_erased_flash_verifies_only_at_four_bytes(void) {
  uint8_t erased[256];
  memset(erased, 0xFF, sizeof erased);
  for (size_t len = 0; len <= sizeof erased; len++) {
    if (len == 4) {
      TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, speiz_crc32c(0, erased, len));
    } else {
      TEST_ASSERT_NOT_EQUAL_HEX32(0xFFFFFFFFu, speiz_crc32c(0, erased, len));
    }
  }
}

static void test_zeroed_flash_verifies_only_when_empty(void) {
  uint8_t zeros[256] = {0};
  for (size_t len = 1; len <= sizeof zeros; len++) {
    TEST_ASSERT_NOT_EQUAL_HEX32(0u, speiz_crc32c(0, zeros, len));
  }
}

static void test_continuing_gives_the_same_result_as_one_call(void) {
  uint8_t data[64];
  fill_random(data, sizeof data);
  uint32_t whole = speiz_crc32c(0, data, sizeof data);

  for (size_t split = 0; split <= sizeof data; split++) {
    uint32_t crc = speiz_crc32c(0, data, split);
    crc = speiz_crc32c(crc, data + split, sizeof data - split);
    TEST_ASSERT_EQUAL_HEX32(whole, crc);
  }
}

static void test_zero_length_leaves_the_checksum_unchanged(void) {
  TEST_ASSERT_EQUAL_HEX32(0x12345678u, speiz_crc32c(0x12345678u, NULL, 0));
}

static void test_table_version_matches_bit_by_bit_reference(void) {
  uint8_t data[300];
  for (int round = 0; round < 2000; round++) {
    size_t len = next_random() % (sizeof data + 1);
    fill_random(data, len);
    TEST_ASSERT_EQUAL_HEX32(reference_crc32c(0, data, len), speiz_crc32c(0, data, len));
  }
}

static void test_every_single_bit_flip_is_detected(void) {
  uint8_t chunk[256];
  fill_random(chunk, sizeof chunk);
  uint32_t good = speiz_crc32c(0, chunk, sizeof chunk);

  for (size_t bit = 0; bit < sizeof chunk * 8; bit++) {
    chunk[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    TEST_ASSERT_NOT_EQUAL_HEX32(good, speiz_crc32c(0, chunk, sizeof chunk));
    chunk[bit / 8] ^= (uint8_t)(1u << (bit % 8));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_standard_check_value);
  RUN_TEST(test_empty_input_is_zero);
  RUN_TEST(test_single_byte);
  RUN_TEST(test_rfc3720_vectors);
  RUN_TEST(test_erased_flash_verifies_only_at_four_bytes);
  RUN_TEST(test_zeroed_flash_verifies_only_when_empty);
  RUN_TEST(test_continuing_gives_the_same_result_as_one_call);
  RUN_TEST(test_zero_length_leaves_the_checksum_unchanged);
  RUN_TEST(test_table_version_matches_bit_by_bit_reference);
  RUN_TEST(test_every_single_bit_flip_is_detected);
  return UNITY_END();
}
