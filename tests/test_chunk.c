/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_bytes.h"
#include "speiz_chunk.h"
#include "speiz_crc32c.h"
#include "unity.h"

#include <string.h>

#define BLOCK_SIZE 512u
#define BLOCK_COUNT 2u
#define PAYLOAD_SIZE 300u
#define HEADER_SIZE 12u
#define SMALLEST_HEADER_SIZE 8u
#define SIZE (HEADER_SIZE + PAYLOAD_SIZE)
#define OFFSET 32u

static uint8_t memory[BLOCK_SIZE * BLOCK_COUNT];
static uint8_t payload[PAYLOAD_SIZE];
static const uint8_t *const chunk = memory + OFFSET;
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_place_t place;
static speiz_chunk_header_t found;

static const speiz_block_header_t BLOCK_HEADER = {
    .boot_id = 7, .first_time = 1000, .crc = 0x11223344u};

static const speiz_chunk_header_t EXAMPLE = {
    .first_time = 6000,
    .boot_id = 7 + 0x65,
    .samples = 200,
    .payload_size = PAYLOAD_SIZE,
    .series = 0x21,
    .second_try = true,
};

static const speiz_chunk_header_t SMALL_CHUNK = {
    .first_time = 1000, .boot_id = 7, .samples = 1, .payload_size = 10};

void setUp(void) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, 1);
  for (uint32_t i = 0; i < PAYLOAD_SIZE; i++) {
    payload[i] = (uint8_t)(i % 251); /* never 0xFF, which looks erased */
  }
  place = (speiz_place_t){.block_header = BLOCK_HEADER};
}
void tearDown(void) {}

static bool write_at(uint32_t off, speiz_chunk_header_t header) {
  return speiz_chunk_write(&flash, &place, off, &header, payload);
}

static void write_example(void) { TEST_ASSERT_TRUE(write_at(OFFSET, EXAMPLE)); }

static int find_from(uint32_t off) {
  place.off = off;
  return speiz_chunk_find(&flash, &place, &found);
}

static void test_every_field_is_written_at_its_offset(void) {
  const uint8_t expected[HEADER_SIZE - 4] = {
      0xA1,       /* series, and restarts follow */
      0x81, 0x4B, /* 101 restarts and a second try, stored as 203: 128 + 75 */
      0xC7,       /* samples - 1 */
      0x82, 0x2C, /* payload size: 2 * 128 + 44 */
      0xCE, 0x10, /* 5000 after the block, stored as 10000: 78 * 128 + 16 */
  };
  write_example();
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, chunk + 4, sizeof expected);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(payload, chunk + HEADER_SIZE, PAYLOAD_SIZE);
}

static void test_crc_covers_payload_block_and_header(void) {
  write_example();
  uint32_t crc = speiz_crc32c(0, payload, PAYLOAD_SIZE);
  crc = speiz_crc32c(crc ^ BLOCK_HEADER.crc, chunk + 4, HEADER_SIZE - 4);
  TEST_ASSERT_EQUAL_HEX32(crc, GET_LE32(chunk));
}

static void test_written_chunk_is_valid(void) {
  write_example();
  TEST_ASSERT_EQUAL_INT(1, find_from(OFFSET));
  TEST_ASSERT_EQUAL_UINT32(OFFSET + SIZE, place.off);
  TEST_ASSERT_EQUAL_HEX64(EXAMPLE.first_time, found.first_time);
  TEST_ASSERT_EQUAL_UINT16(EXAMPLE.samples, found.samples);
  TEST_ASSERT_EQUAL_UINT16(EXAMPLE.payload_size, found.payload_size);
  TEST_ASSERT_EQUAL_HEX8(EXAMPLE.series, found.series);
  TEST_ASSERT_EQUAL_UINT32(EXAMPLE.boot_id, found.boot_id);
  TEST_ASSERT_TRUE(found.second_try);
  TEST_ASSERT_EQUAL_HEX32(speiz_crc32c(0, payload, PAYLOAD_SIZE), found.payload_crc);
  TEST_ASSERT_EQUAL_UINT32(OFFSET, found.off);
  TEST_ASSERT_EQUAL_UINT32(OFFSET + HEADER_SIZE, found.payload_off);
}

static void check_header_size(uint64_t time_since_block, uint16_t payload_size, uint32_t restarts,
                              uint32_t expected) {
  const speiz_chunk_header_t header = {.first_time = BLOCK_HEADER.first_time + time_since_block,
                                       .boot_id = BLOCK_HEADER.boot_id + restarts,
                                       .samples = 1,
                                       .payload_size = payload_size};
  setUp();
  TEST_ASSERT_TRUE(write_at(OFFSET, header));
  TEST_ASSERT_EQUAL_INT(1, find_from(OFFSET));
  TEST_ASSERT_EQUAL_UINT32(OFFSET + expected, found.payload_off);
  TEST_ASSERT_EQUAL_HEX64(header.first_time, found.first_time);
  TEST_ASSERT_EQUAL_UINT16(payload_size, found.payload_size);
  TEST_ASSERT_EQUAL_UINT32(header.boot_id, found.boot_id);
  TEST_ASSERT_FALSE(found.second_try);
}

static void test_header_is_as_small_as_its_numbers_allow(void) {
  check_header_size(0, 1, 0, SMALLEST_HEADER_SIZE);
  check_header_size(0, 1, 1, SMALLEST_HEADER_SIZE + 1);
  check_header_size(0, 1, 63, SMALLEST_HEADER_SIZE + 1);
  check_header_size(0, 1, 64, SMALLEST_HEADER_SIZE + 2);
  check_header_size(0, 1, SPEIZ_CHUNK_MAX_RESTARTS, SMALLEST_HEADER_SIZE + 2);
  check_header_size(0, 127, 0, SMALLEST_HEADER_SIZE);
  check_header_size(0, 128, 0, SMALLEST_HEADER_SIZE + 1);
  check_header_size(63, 1, 0, SMALLEST_HEADER_SIZE);
  check_header_size(64, 1, 0, SMALLEST_HEADER_SIZE + 1);
  check_header_size((uint64_t)-64, 1, 0, SMALLEST_HEADER_SIZE);
  check_header_size((uint64_t)-65, 1, 0, SMALLEST_HEADER_SIZE + 1);
  check_header_size(INT64_MAX, 128, 64, SPEIZ_CHUNK_MAX_HEADER_SIZE);
  check_header_size((uint64_t)INT64_MAX + 1, 128, 64, SPEIZ_CHUNK_MAX_HEADER_SIZE);
}

static void test_too_many_restarts_need_another_block(void) {
  speiz_chunk_header_t header = SMALL_CHUNK;
  header.boot_id = BLOCK_HEADER.boot_id + SPEIZ_CHUNK_MAX_RESTARTS + 1;
  TEST_ASSERT_FALSE(write_at(OFFSET, header));
  TEST_ASSERT_EQUAL_UINT32(0, ram.prog_calls);
}

static void test_every_number_of_samples_survives(void) {
  speiz_chunk_header_t header = SMALL_CHUNK;
  for (header.samples = 1; header.samples <= SPEIZ_CHUNK_MAX_SAMPLES; header.samples++) {
    setUp();
    TEST_ASSERT_TRUE(write_at(OFFSET, header));
    TEST_ASSERT_EQUAL_INT(1, find_from(OFFSET));
    TEST_ASSERT_EQUAL_UINT16(header.samples, found.samples);
  }
}

static void test_chunk_only_counts_in_its_own_block(void) {
  write_example();
  place.block_header.crc ^= 1;
  TEST_ASSERT_EQUAL_INT(0, find_from(OFFSET));
}

static void test_erased_and_zeroed_flash_hold_no_chunk(void) {
  TEST_ASSERT_EQUAL_INT(0, find_from(OFFSET));
  TEST_ASSERT_EQUAL_UINT32(OFFSET, place.off);
  memset(memory, 0, sizeof memory);
  TEST_ASSERT_EQUAL_INT(0, find_from(OFFSET));
  TEST_ASSERT_EQUAL_UINT32(BLOCK_SIZE, place.off);
}

static void test_chunk_without_a_payload_does_not_count(void) {
  speiz_chunk_header_t empty = SMALL_CHUNK;
  empty.payload_size = 0;
  TEST_ASSERT_TRUE(write_at(OFFSET, empty));
  TEST_ASSERT_EQUAL_INT(0, find_from(OFFSET));
}

/* A chunk full of zeros. Only its start is stored, because all of it is too much for a small chip.
 */
static uint8_t large_chunk[32];

static int prog_start(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  (void)ctx;
  (void)block;
  if (off < sizeof large_chunk) {
    memcpy(large_chunk + off, buf, len);
  }
  return 0;
}

static int read_start_and_zeros(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  (void)ctx;
  (void)block;
  for (uint32_t i = 0; i < len; i++) {
    ((uint8_t *)buf)[i] = off + i < sizeof large_chunk ? large_chunk[off + i] : 0;
  }
  return 0;
}

static void test_largest_payload_has_4096_bytes(void) {
  static const uint8_t zeros[4097];
  speiz_chunk_header_t header = SMALL_CHUNK;
  flash.block_size = 8192;
  flash.prog = prog_start;
  flash.read = read_start_and_zeros;

  header.payload_size = 4096;
  TEST_ASSERT_TRUE(speiz_chunk_write(&flash, &place, 0, &header, zeros));
  TEST_ASSERT_EQUAL_INT(1, find_from(0));
  header.payload_size = 4097;
  TEST_ASSERT_TRUE(speiz_chunk_write(&flash, &place, 0, &header, zeros));
  TEST_ASSERT_EQUAL_INT(0, find_from(0));
}

static void test_no_chunk_fits_at_the_end_of_a_block(void) {
  memset(memory, 0x01, sizeof memory);
  for (uint32_t off = BLOCK_SIZE - 8; off <= BLOCK_SIZE; off++) {
    TEST_ASSERT_EQUAL_INT(0, find_from(off));
    TEST_ASSERT_EQUAL_UINT32(BLOCK_SIZE, place.off);
  }
}

static void test_every_single_flipped_bit_is_noticed(void) {
  write_example();
  for (uint32_t bit = 0; bit < SIZE * 8; bit++) {
    memory[OFFSET + bit / 8] ^= (uint8_t)(1u << (bit % 8));
    TEST_ASSERT_EQUAL_INT(0, find_from(OFFSET));
    memory[OFFSET + bit / 8] ^= (uint8_t)(1u << (bit % 8));
  }
}

static void test_torn_chunk_is_never_valid(void) {
  for (uint32_t cut = 0; cut < SIZE; cut++) {
    setUp();
    speiz_flash_ram_cut_power_after(&ram, cut);
    TEST_ASSERT_TRUE(write_at(OFFSET, EXAMPLE));
    speiz_flash_ram_power_on(&ram);
    TEST_ASSERT_EQUAL_INT(0, find_from(OFFSET));
    TEST_ASSERT_EQUAL_UINT32(OFFSET + cut, place.off);
  }
}

static void test_search_ends_at_the_unit_where_the_erased_rest_begins(void) {
  for (uint32_t used = 0; used < BLOCK_SIZE; used += 7) {
    setUp();
    memory[used] = 0xFE;
    for (flash.prog_size = 1; flash.prog_size <= 32; flash.prog_size *= 2) {
      const uint32_t erased_rest = (used / flash.prog_size + 1) * flash.prog_size;
      for (uint32_t off = 0; off <= BLOCK_SIZE; off += 32) {
        TEST_ASSERT_EQUAL_INT(0, find_from(off));
        TEST_ASSERT_EQUAL_UINT32(off > used ? off : erased_rest, place.off);
      }
    }
  }
}

static void test_chunk_is_found_behind_damage_anywhere(void) {
  const speiz_chunk_header_t header = {.first_time = 1001,
                                       .boot_id = BLOCK_HEADER.boot_id,
                                       .samples = 1,
                                       .payload_size = 32 - SMALLEST_HEADER_SIZE};
  const uint32_t off = OFFSET + 64;
  TEST_ASSERT_TRUE(write_at(off, header));

  for (uint32_t damaged = OFFSET; damaged < off; damaged++) {
    memory[damaged] = 0;
    for (flash.prog_size = 1; flash.prog_size <= 32; flash.prog_size *= 2) {
      TEST_ASSERT_EQUAL_INT(1, find_from(OFFSET));
      TEST_ASSERT_EQUAL_HEX64(1001, found.first_time);
      TEST_ASSERT_EQUAL_UINT32(off + 32, place.off);
    }
    memory[damaged] = 0xFF;
  }
}

static void test_long_damage_is_skipped_with_few_reads(void) {
  const uint32_t damaged = 100;
  memset(memory + OFFSET, 0, damaged);
  speiz_flash_ram_fail_read_after(&ram, 2 * damaged);
  TEST_ASSERT_EQUAL_INT(0, find_from(OFFSET));
  TEST_ASSERT_EQUAL_UINT32(OFFSET + damaged, place.off);
}

/* The fake flash checks that they never cross a multiple of 32. */
static void test_chunk_is_written_with_as_few_writes_as_possible(void) {
  for (uint32_t off = OFFSET; off <= OFFSET + 32; off++) {
    for (uint16_t payload_size = 1; payload_size <= 100; payload_size++) {
      const uint32_t last = off + SMALLEST_HEADER_SIZE + payload_size - 1u;
      speiz_chunk_header_t header = SMALL_CHUNK;
      header.payload_size = payload_size;
      setUp();
      TEST_ASSERT_TRUE(write_at(off, header));
      TEST_ASSERT_EQUAL_UINT32(last / 32 - off / 32 + 1, ram.prog_calls);
      TEST_ASSERT_EQUAL_INT(1, find_from(off));
    }
  }
}

static void test_chunk_is_padded_to_whole_program_units(void) {
  const uint32_t size = SMALLEST_HEADER_SIZE + 10;
  for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
    const uint32_t padded_size = (size + prog_size - 1) / prog_size * prog_size;
    setUp();
    ram.prog_size = flash.prog_size = prog_size;
    TEST_ASSERT_TRUE(write_at(OFFSET, SMALL_CHUNK));
    TEST_ASSERT_EQUAL_UINT32(padded_size, ram.prog_bytes);
    TEST_ASSERT_EACH_EQUAL_HEX8(0xFF, chunk + size, 32);
    TEST_ASSERT_EQUAL_INT(1, find_from(OFFSET));
    TEST_ASSERT_EQUAL_UINT32(OFFSET + padded_size, place.off);
  }
}

static void test_chunk_needs_room_for_all_its_program_units(void) {
  const uint32_t padded_size = 32; /* of SMALLEST_HEADER_SIZE + 10 bytes */
  ram.prog_size = flash.prog_size = 16;
  TEST_ASSERT_FALSE(write_at(BLOCK_SIZE, SMALL_CHUNK));
  TEST_ASSERT_FALSE(write_at(BLOCK_SIZE - 16, SMALL_CHUNK));
  TEST_ASSERT_EQUAL_UINT32(0, ram.prog_calls);
  TEST_ASSERT_TRUE(write_at(BLOCK_SIZE - padded_size, SMALL_CHUNK));
}

static void test_read_error_is_reported_at_every_read(void) {
  const uint32_t reads = 1 + PAYLOAD_SIZE / 20; /* the header, then the payload in parts */
  write_example();
  for (uint32_t failing = 0; failing < reads; failing++) {
    speiz_flash_ram_fail_read_after(&ram, failing);
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, find_from(OFFSET));
    TEST_ASSERT_EQUAL_UINT32(OFFSET, place.off);
    TEST_ASSERT_EQUAL_INT(1, find_from(OFFSET));
  }
}

static void test_search_continues_after_a_read_error(void) {
  write_example();
  memory[OFFSET] ^= 1;
  for (uint32_t failing = 0;; failing++) {
    speiz_flash_ram_fail_read_after(&ram, failing);
    int result = find_from(OFFSET);
    if (result == 0) {
      TEST_ASSERT_GREATER_THAN_UINT32(SIZE, failing);
      break;
    }
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, result);
    TEST_ASSERT_EQUAL_INT(0, speiz_chunk_find(&flash, &place, &found));
    TEST_ASSERT_EQUAL_UINT32(OFFSET + SIZE, place.off);
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_every_field_is_written_at_its_offset);
  RUN_TEST(test_crc_covers_payload_block_and_header);
  RUN_TEST(test_written_chunk_is_valid);
  RUN_TEST(test_header_is_as_small_as_its_numbers_allow);
  RUN_TEST(test_too_many_restarts_need_another_block);
  RUN_TEST(test_every_number_of_samples_survives);
  RUN_TEST(test_chunk_only_counts_in_its_own_block);
  RUN_TEST(test_erased_and_zeroed_flash_hold_no_chunk);
  RUN_TEST(test_chunk_without_a_payload_does_not_count);
  RUN_TEST(test_largest_payload_has_4096_bytes);
  RUN_TEST(test_no_chunk_fits_at_the_end_of_a_block);
  RUN_TEST(test_every_single_flipped_bit_is_noticed);
  RUN_TEST(test_torn_chunk_is_never_valid);
  RUN_TEST(test_search_ends_at_the_unit_where_the_erased_rest_begins);
  RUN_TEST(test_chunk_is_found_behind_damage_anywhere);
  RUN_TEST(test_long_damage_is_skipped_with_few_reads);
  RUN_TEST(test_chunk_is_written_with_as_few_writes_as_possible);
  RUN_TEST(test_chunk_is_padded_to_whole_program_units);
  RUN_TEST(test_chunk_needs_room_for_all_its_program_units);
  RUN_TEST(test_read_error_is_reported_at_every_read);
  RUN_TEST(test_search_continues_after_a_read_error);
  return UNITY_END();
}
