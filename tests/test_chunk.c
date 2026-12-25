/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_chunk.h"
#include "speiz_crc32c.h"
#include "unity.h"

#include <string.h>

#define BLOCK_SIZE 256u
#define BLOCK_COUNT 2u
#define PAYLOAD_SIZE 50u
#define OFFSET 32u

static uint8_t memory[BLOCK_SIZE * BLOCK_COUNT];
static uint8_t chunk[SPEIZ_CHUNK_HEADER_SIZE + PAYLOAD_SIZE];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_chunk_state_t state;
static speiz_chunk_header_t found;

static const speiz_chunk_header_t EXAMPLE = {
    .first_time = 0x02030405060708ull,
    .payload_size = PAYLOAD_SIZE,
    .series = 0x21,
    .codec = 0x43,
    .restarts = 0x65,
    .second_try = true,
};

void setUp(void) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, 1);
  for (uint32_t i = 0; i < PAYLOAD_SIZE; i++) {
    chunk[SPEIZ_CHUNK_HEADER_SIZE + i] = (uint8_t)(i * 7);
  }
  speiz_chunk_seal(chunk, &EXAMPLE);
}
void tearDown(void) {}

static speiz_chunk_state_t check_at(uint32_t off) {
  TEST_ASSERT_EQUAL_INT(0, speiz_chunk_check(&flash, 0, off, &state, &found));
  return state;
}

static void test_seal_writes_every_field_at_its_offset(void) {
  const uint8_t expected[12] = {0x21, 0x43, 50, 0, 0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0xE5};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, chunk, sizeof expected);
}

static void test_seal_covers_header_and_payload_with_the_crc(void) {
  uint8_t covered[12 + PAYLOAD_SIZE];
  memcpy(covered, chunk, 11);
  memcpy(covered + 11, chunk + SPEIZ_CHUNK_HEADER_SIZE, PAYLOAD_SIZE);
  covered[11 + PAYLOAD_SIZE] = chunk[11];
  uint32_t crc = speiz_crc32c(0, covered, sizeof covered);
  const uint8_t expected[4] = {(uint8_t)crc, (uint8_t)(crc >> 8), (uint8_t)(crc >> 16),
                               (uint8_t)(crc >> 24)};
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, chunk + 12, 4);
}

static void test_written_chunk_is_valid(void) {
  flash.prog(flash.ctx, 0, OFFSET, chunk, sizeof chunk);
  TEST_ASSERT_EQUAL_INT(SPEIZ_CHUNK_VALID, check_at(OFFSET));
  TEST_ASSERT_EQUAL_HEX8(EXAMPLE.series, found.series);
  TEST_ASSERT_EQUAL_HEX8(EXAMPLE.codec, found.codec);
  TEST_ASSERT_EQUAL_UINT16(EXAMPLE.payload_size, found.payload_size);
  TEST_ASSERT_EQUAL_HEX64(EXAMPLE.first_time, found.first_time);
  TEST_ASSERT_EQUAL_HEX8(EXAMPLE.restarts, found.restarts);
  TEST_ASSERT_TRUE(found.second_try);
}

static void test_content_crc_is_the_same_for_every_try(void) {
  speiz_chunk_header_t header = EXAMPLE;
  flash.prog(flash.ctx, 0, OFFSET, chunk, sizeof chunk);
  check_at(OFFSET);
  uint32_t content_crc = found.content_crc;

  header.restarts = 0;
  header.second_try = false;
  speiz_chunk_seal(chunk, &header);
  flash.prog(flash.ctx, 1, OFFSET, chunk, sizeof chunk);
  TEST_ASSERT_EQUAL_INT(0, speiz_chunk_check(&flash, 1, OFFSET, &state, &found));
  TEST_ASSERT_EQUAL_INT(SPEIZ_CHUNK_VALID, state);
  TEST_ASSERT_EQUAL_HEX32(content_crc, found.content_crc);
  TEST_ASSERT_FALSE(found.second_try);
}

static void test_erased_and_zeroed_flash_hold_no_chunk(void) {
  TEST_ASSERT_EQUAL_INT(SPEIZ_CHUNK_NONE, check_at(OFFSET));
  memset(memory, 0, sizeof memory);
  TEST_ASSERT_EQUAL_INT(SPEIZ_CHUNK_NONE, check_at(OFFSET));
}

static void test_no_chunk_fits_at_the_end_of_a_block(void) {
  for (uint32_t off = BLOCK_SIZE - SPEIZ_CHUNK_HEADER_SIZE; off <= BLOCK_SIZE; off++) {
    TEST_ASSERT_EQUAL_INT(SPEIZ_CHUNK_NONE, check_at(off));
  }
}

static void test_every_single_flipped_bit_is_noticed(void) {
  flash.prog(flash.ctx, 0, OFFSET, chunk, sizeof chunk);
  for (uint32_t bit = 0; bit < sizeof chunk * 8; bit++) {
    memory[OFFSET + bit / 8] ^= (uint8_t)(1u << (bit % 8));
    TEST_ASSERT_NOT_EQUAL_INT(SPEIZ_CHUNK_VALID, check_at(OFFSET));
    memory[OFFSET + bit / 8] ^= (uint8_t)(1u << (bit % 8));
  }
}

static void test_torn_chunk_is_never_valid(void) {
  for (uint32_t cut = 0; cut < sizeof chunk; cut++) {
    speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, 1);
    speiz_flash_ram_cut_power_after(&ram, cut);
    TEST_ASSERT_EQUAL_INT(-1, flash.prog(flash.ctx, 0, OFFSET, chunk, sizeof chunk));
    speiz_flash_ram_power_on(&ram);
    TEST_ASSERT_NOT_EQUAL_INT(SPEIZ_CHUNK_VALID, check_at(OFFSET));
  }
}

static void test_size_is_rounded_up_to_whole_program_units(void) {
  flash.prog_size = 1;
  TEST_ASSERT_EQUAL_UINT32(17, speiz_chunk_size_on_flash(&flash, 1));
  flash.prog_size = 8;
  TEST_ASSERT_EQUAL_UINT32(24, speiz_chunk_size_on_flash(&flash, 1));
  TEST_ASSERT_EQUAL_UINT32(24, speiz_chunk_size_on_flash(&flash, 8));
  TEST_ASSERT_EQUAL_UINT32(32, speiz_chunk_size_on_flash(&flash, 9));
}

static void test_read_error_is_reported_at_every_read(void) {
  const uint32_t reads = 1 + (PAYLOAD_SIZE + 31) / 32;
  flash.prog(flash.ctx, 0, OFFSET, chunk, sizeof chunk);
  for (uint32_t failing = 0; failing < reads; failing++) {
    speiz_flash_ram_fail_read_after(&ram, failing);
    TEST_ASSERT_EQUAL_INT(-1, speiz_chunk_check(&flash, 0, OFFSET, &state, &found));
    TEST_ASSERT_EQUAL_INT(SPEIZ_CHUNK_VALID, check_at(OFFSET));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_seal_writes_every_field_at_its_offset);
  RUN_TEST(test_seal_covers_header_and_payload_with_the_crc);
  RUN_TEST(test_written_chunk_is_valid);
  RUN_TEST(test_content_crc_is_the_same_for_every_try);
  RUN_TEST(test_erased_and_zeroed_flash_hold_no_chunk);
  RUN_TEST(test_no_chunk_fits_at_the_end_of_a_block);
  RUN_TEST(test_every_single_flipped_bit_is_noticed);
  RUN_TEST(test_torn_chunk_is_never_valid);
  RUN_TEST(test_size_is_rounded_up_to_whole_program_units);
  RUN_TEST(test_read_error_is_reported_at_every_read);
  return UNITY_END();
}
