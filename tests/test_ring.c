/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_block.h"
#include "speiz_bytes.h"
#include "speiz_crc32c.h"
#include "speiz_ring.h"
#include "unity.h"

#define BLOCK_SIZE 256u
#define BLOCK_COUNT 4u

static uint8_t memory[BLOCK_SIZE * BLOCK_COUNT];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_ring_t ring;

void setUp(void) {
  speiz_flash_ram_init(&ram, &flash, memory, BLOCK_SIZE, BLOCK_COUNT, 4);
  ram.strict = true;
}
void tearDown(void) {}

static void write_header(uint32_t block, uint32_t seq, uint32_t boot_id) {
  speiz_block_header_t header = {.block_seq = seq, .boot_id = boot_id};
  TEST_ASSERT_EQUAL_INT(0, speiz_block_header_write(&flash, block, &header));
}

static void write_torn_header(uint32_t block, uint32_t seq, uint32_t units) {
  speiz_block_header_t header = {.block_seq = seq};
  speiz_flash_ram_cut_power_after(&ram, units);
  TEST_ASSERT_EQUAL_INT(-1, speiz_block_header_write(&flash, block, &header));
  speiz_flash_ram_power_on(&ram);
}

static uint32_t used_blocks(void) {
  uint32_t used = 0;
  for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
    speiz_block_header_t header;
    used += speiz_block_header_read(&flash, block, &header) == SPEIZ_BLOCK_VALID;
  }
  return used;
}

static speiz_place_t before_oldest_block(void) {
  return (speiz_place_t){.block_header.block_seq = ring.next_seq - 0x80000000u};
}

static uint32_t oldest_block(void) {
  speiz_place_t place = before_oldest_block();
  TEST_ASSERT_EQUAL_INT(1, speiz_ring_next_block(&ring, &place));
  return place.block;
}

static void expect_ring(uint32_t used, uint32_t oldest, uint32_t newest, uint32_t newest_seq) {
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
  TEST_ASSERT_EQUAL_UINT32(used, used_blocks());
  TEST_ASSERT_EQUAL_UINT32(oldest, oldest_block());
  TEST_ASSERT_EQUAL_UINT32(newest, ring.newest.block);
  TEST_ASSERT_EQUAL_HEX32(newest_seq + 1, ring.next_seq);
}

static void test_empty_chip_has_no_used_blocks(void) {
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
  TEST_ASSERT_EQUAL_UINT32(SPEIZ_RING_NO_BLOCK, ring.newest.block);
  TEST_ASSERT_EQUAL_UINT32(1, ring.next_seq);
  speiz_place_t place = before_oldest_block();
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_next_block(&ring, &place));
}

static void test_single_block_is_both_oldest_and_newest(void) {
  write_header(2, 1, 9);
  expect_ring(1, 2, 2, 1);
  TEST_ASSERT_EQUAL_UINT32(9, ring.newest.block_header.boot_id);
}

static void test_partly_filled_ring(void) {
  write_header(0, 1, 1);
  write_header(1, 2, 1);
  write_header(2, 3, 2);
  expect_ring(3, 0, 2, 3);
  TEST_ASSERT_EQUAL_UINT32(2, ring.newest.block_header.boot_id);
}

static void test_ring_that_has_started_overwriting(void) {
  write_header(0, 7, 3);
  write_header(1, 8, 4);
  write_header(2, 5, 1);
  write_header(3, 6, 2);
  expect_ring(4, 2, 1, 8);
  TEST_ASSERT_EQUAL_UINT32(4, ring.newest.block_header.boot_id);
}

static void test_every_position_also_when_the_counter_wraps(void) {
  for (uint32_t first_seq = 0xFFFFFFF8u; first_seq != 8; first_seq++) {
    for (uint32_t oldest = 0; oldest < BLOCK_COUNT; oldest++) {
      setUp();
      for (uint32_t i = 0; i < BLOCK_COUNT; i++) {
        write_header((oldest + i) % BLOCK_COUNT, first_seq + i, 1);
      }
      expect_ring(BLOCK_COUNT, oldest, (oldest + BLOCK_COUNT - 1) % BLOCK_COUNT,
                  first_seq + BLOCK_COUNT - 1);
    }
  }
}

static void expect_newest_of_two(uint32_t seq_of_block_0, uint32_t seq_of_block_1, int newest) {
  speiz_place_t block_0 = {.block_header.block_seq = seq_of_block_0};
  setUp();
  write_header(0, seq_of_block_0, 1);
  write_header(1, seq_of_block_1, 1);
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
  TEST_ASSERT_EQUAL_UINT32(newest, ring.newest.block);
  TEST_ASSERT_EQUAL_INT(newest, speiz_ring_next_block(&ring, &block_0));
}

static void test_newer_means_less_than_half_the_number_range_ahead(void) {
  expect_newest_of_two(1, 2, 1);
  expect_newest_of_two(2, 1, 0);
  expect_newest_of_two(7, 7, 0);
  expect_newest_of_two(3, 1000, 1);
  expect_newest_of_two(0, 0x7FFFFFFFu, 1);
  expect_newest_of_two(0, 0x80000000u, 0);
  expect_newest_of_two(0xFFFFFFFFu, 0, 1);
  expect_newest_of_two(0, 0xFFFFFFFFu, 0);
  expect_newest_of_two(0xFFFFFFF0u, 5, 1);
  expect_newest_of_two(5, 0xFFFFFFF0u, 0);
}

static void test_torn_newest_header_falls_back_to_the_block_before(void) {
  for (uint32_t units = 0; units < SPEIZ_BLOCK_HEADER_SIZE / 4; units++) {
    setUp();
    write_header(0, 1, 1);
    write_header(1, 2, 1);
    write_torn_header(2, 3, units);
    expect_ring(2, 0, 1, 2);
  }
}

static void write_unsupported_header(uint32_t block, uint32_t seq) {
  uint8_t *header = memory + block * BLOCK_SIZE;
  write_header(block, seq, 1);
  header[4] = SPEIZ_FORMAT_MAJOR + 1;
  put_le32(header + 28, speiz_crc32c(0, header, 28));
}

static void test_corrupt_block_in_the_middle_is_skipped(void) {
  write_header(0, 1, 1);
  write_header(1, 2, 1);
  write_header(2, 3, 1);
  memory[1 * BLOCK_SIZE + 8] ^= 0x01;
  expect_ring(2, 0, 2, 3);
}

static void test_unsupported_block_is_not_used(void) {
  write_header(0, 1, 1);
  write_unsupported_header(1, 2);
  expect_ring(1, 0, 0, 1);
}

static void test_scan_only_reads(void) {
  write_header(0, 1, 1);
  uint32_t prog_calls = ram.prog_calls;
  expect_ring(1, 0, 0, 1);
  TEST_ASSERT_EQUAL_UINT32(prog_calls, ram.prog_calls);
  TEST_ASSERT_EQUAL_UINT32(0, ram.erase_calls);
}

static void test_read_error_is_reported(void) {
  ram.powered = false;
  TEST_ASSERT_EQUAL_INT(-1, speiz_ring_scan(&ring, &flash));
}

static void expect_same_as_a_fresh_scan(void) {
  speiz_ring_t fresh;
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&fresh, &flash));
  TEST_ASSERT_EQUAL_UINT32(fresh.newest.block, ring.newest.block);
  TEST_ASSERT_EQUAL_UINT32(fresh.tried_block, ring.tried_block);
  TEST_ASSERT_EQUAL_HEX32(fresh.next_seq, ring.next_seq);
  TEST_ASSERT_EQUAL_UINT32(fresh.newest.block_header.boot_id, ring.newest.block_header.boot_id);
  TEST_ASSERT_EQUAL_HEX32(fresh.newest.block_header.crc, ring.newest.block_header.crc);
  TEST_ASSERT_EQUAL_UINT32(fresh.newest.off, ring.newest.off);
}

static void scan_and_advance(uint32_t times) {
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
  for (uint32_t i = 0; i < times; i++) {
    TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, i, 0));
  }
}

static void expect_flash_is_refused(uint32_t block_size, uint32_t block_count, uint16_t prog_size) {
  speiz_flash_t bad = flash;
  bad.block_size = block_size;
  bad.block_count = block_count;
  bad.prog_size = prog_size;
  TEST_ASSERT_EQUAL_INT(-1, speiz_ring_scan(&ring, &bad));
}

static void test_unusable_flash_settings_are_refused(void) {
  expect_flash_is_refused(BLOCK_SIZE, 0, 4);
  expect_flash_is_refused(BLOCK_SIZE, 1, 4);
  expect_flash_is_refused(BLOCK_SIZE, BLOCK_COUNT, 0);
  expect_flash_is_refused(BLOCK_SIZE, BLOCK_COUNT, 3);
  expect_flash_is_refused(BLOCK_SIZE, BLOCK_COUNT, 64);
  expect_flash_is_refused(SPEIZ_MIN_BLOCK_SIZE / 2, BLOCK_COUNT, 4);
  expect_flash_is_refused(BLOCK_SIZE - SPEIZ_BLOCK_HEADER_SIZE, BLOCK_COUNT, 4);
}

static void test_smallest_flash_settings_work(void) {
  speiz_flash_ram_init(&ram, &flash, memory, SPEIZ_MIN_BLOCK_SIZE, 2, 1);
  scan_and_advance(3);
  TEST_ASSERT_EQUAL_UINT32(0, ring.newest.block);
}

static void test_first_advance_starts_at_block_0(void) {
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 7, 0x1122334455ull, 0xCAFE));
  expect_ring(1, 0, 0, 1);

  speiz_block_header_t header;
  TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_VALID, speiz_block_header_read(&flash, 0, &header));
  TEST_ASSERT_EQUAL_UINT32(7, header.boot_id);
  TEST_ASSERT_EQUAL_HEX64(0x1122334455ull, header.first_time);
  TEST_ASSERT_EQUAL_HEX32(0xCAFE, header.schema_hash);
}

static void test_going_around_the_ring_matches_a_fresh_scan(void) {
  scan_and_advance(0);
  for (uint32_t i = 0; i < 3 * BLOCK_COUNT; i++) {
    TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, 0, 0));
    TEST_ASSERT_EQUAL_UINT32(i % BLOCK_COUNT, ring.newest.block);
    TEST_ASSERT_EQUAL_UINT32(i < BLOCK_COUNT ? i + 1 : BLOCK_COUNT, used_blocks());
    TEST_ASSERT_EQUAL_UINT32(i + 1, ram.erase_calls);
    expect_same_as_a_fresh_scan();
  }
}

static void test_advance_across_the_counter_wrap(void) {
  write_header(0, 0xFFFFFFFDu, 1);
  scan_and_advance(0);
  for (uint32_t i = 0; i < 2 * BLOCK_COUNT; i++) {
    TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, 0, 0));
    expect_same_as_a_fresh_scan();
  }
  TEST_ASSERT_EQUAL_HEX32(6, ring.next_seq);
}

static void corrupt_blocks_and_scan(uint32_t blocks) {
  for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
    if (blocks & (1u << block)) {
      memory[block * BLOCK_SIZE] = 0;
    }
  }
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
}

static void test_advance_with_corrupt_blocks_anywhere(void) {
  for (uint32_t corrupt = 0; corrupt < 1u << BLOCK_COUNT; corrupt++) {
    setUp();
    scan_and_advance(BLOCK_COUNT + 2);
    corrupt_blocks_and_scan(corrupt);
    for (uint32_t i = 0; i < 2 * BLOCK_COUNT; i++) {
      TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, 0, 0));
      expect_same_as_a_fresh_scan();
    }
    TEST_ASSERT_EQUAL_UINT32(BLOCK_COUNT, used_blocks());
  }
}

static void test_advance_never_erases_unsupported_blocks(void) {
  for (uint32_t unsupported = 0; unsupported < BLOCK_COUNT; unsupported++) {
    setUp();
    scan_and_advance(1);
    for (uint32_t i = 1; i <= unsupported; i++) {
      write_unsupported_header(i, 1 + i);
    }
    uint32_t erase_calls = ram.erase_calls;
    TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
    ring.protected_block = 0;
    if (unsupported == BLOCK_COUNT - 1) {
      TEST_ASSERT_EQUAL_INT(-1, speiz_ring_advance(&ring, 1, 0, 0));
      TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
      TEST_ASSERT_EQUAL_UINT32(0, ring.newest.block);
    } else {
      TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, 0, 0));
      TEST_ASSERT_EQUAL_UINT32(erase_calls + 1, ram.erase_calls);
      TEST_ASSERT_EQUAL_UINT32(unsupported + 1, ring.newest.block);
    }
  }
}

static void test_protected_block_is_never_erased(void) {
  for (uint32_t protected_block = 0; protected_block < BLOCK_COUNT; protected_block++) {
    setUp();
    scan_and_advance(BLOCK_COUNT);
    ring.protected_block = protected_block;
    for (uint32_t i = 0; i < 3 * BLOCK_COUNT; i++) {
      TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, 0, 0));
    }
    speiz_block_header_t header;
    TEST_ASSERT_EQUAL_INT(SPEIZ_BLOCK_VALID,
                          speiz_block_header_read(&flash, protected_block, &header));
    TEST_ASSERT_EQUAL_UINT32(1 + protected_block, header.block_seq);
  }
}

static void expect_blocks(const uint32_t *expected, uint32_t count) {
  speiz_place_t place = before_oldest_block();
  for (uint32_t i = 0; i < count; i++) {
    TEST_ASSERT_EQUAL_INT(1, speiz_ring_next_block(&ring, &place));
    TEST_ASSERT_EQUAL_UINT32(expected[i], place.block);
    TEST_ASSERT_EQUAL_UINT32(SPEIZ_BLOCK_HEADER_SIZE, place.off);
  }
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_next_block(&ring, &place));
  TEST_ASSERT_EQUAL_UINT32(expected[count - 1], place.block);
}

static void test_blocks_are_read_in_the_order_of_their_numbers(void) {
  const uint32_t all[] = {1, 3, 0, 2};
  const uint32_t without_3[] = {1, 0, 2};

  for (uint32_t first_seq = 0xFFFFFFF0u; first_seq != 5; first_seq++) {
    setUp();
    write_header(1, first_seq, 1);
    write_header(3, first_seq + 4, 1);
    write_header(0, first_seq + 5, 1);
    write_header(2, first_seq + 9, 1);
    TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
    expect_blocks(all, 4);
    memory[3 * BLOCK_SIZE] = 0;
    expect_blocks(without_3, 3);
  }
}

static void test_blocks_can_be_in_any_order_on_the_chip(void) {
  uint32_t orders = 0;
  for (uint32_t i = 0; i < 256; i++) {
    const uint32_t order[] = {i % 4, i / 4 % 4, i / 16 % 4, i / 64};
    if ((1u << order[0] | 1u << order[1] | 1u << order[2] | 1u << order[3]) != 0xF) {
      continue;
    }
    orders++;
    setUp();
    for (uint32_t k = 0; k < BLOCK_COUNT; k++) {
      write_header(order[k], 0xFFFFFFFEu + k, 1);
    }
    TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
    expect_blocks(order, BLOCK_COUNT);
  }
  TEST_ASSERT_EQUAL_UINT32(4 * 3 * 2, orders);
}

static void test_reading_ends_even_if_every_number_is_newer_than_another(void) {
  write_header(0, 0, 1);
  write_header(1, 0x60000000u, 1);
  write_header(2, 0xC0000000u, 1);
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));

  speiz_place_t place = before_oldest_block();
  uint32_t blocks = 0;
  while (speiz_ring_next_block(&ring, &place) == 1) {
    TEST_ASSERT_LESS_THAN_UINT32(BLOCK_COUNT, blocks++);
  }
  TEST_ASSERT_EQUAL_UINT32(ring.newest.block, place.block);
}

static void test_reading_continues_after_a_read_error_in_a_header(void) {
  const uint32_t reads = BLOCK_COUNT + 1; /* the header of the next block is read twice */
  scan_and_advance(BLOCK_COUNT + 2);
  for (uint32_t failing = 0; failing < reads; failing++) {
    speiz_place_t place = before_oldest_block();
    speiz_place_t before = place;
    speiz_flash_ram_fail_read_after(&ram, failing);
    TEST_ASSERT_EQUAL_INT(-1, speiz_ring_next_block(&ring, &place));
    TEST_ASSERT_EQUAL_MEMORY(&before, &place, sizeof place);
    TEST_ASSERT_EQUAL_INT(1, speiz_ring_next_block(&ring, &place));
    TEST_ASSERT_EQUAL_UINT32(2, place.block);
  }
}

static void write_header_with_other_settings(uint32_t block) {
  flash.prog_size = 8;
  write_header(block, 1 + block, 1);
  flash.prog_size = 4;
}

static void test_one_block_with_other_settings_is_enough_to_refuse_the_flash(void) {
  for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
    setUp();
    write_header((block + 1) % BLOCK_COUNT, 7, 1);
    write_header_with_other_settings(block);
    TEST_ASSERT_EQUAL_INT(-1, speiz_ring_scan(&ring, &flash));
    TEST_ASSERT_EQUAL_UINT32(0, ram.erase_calls);
  }
}

static void test_advance_never_erases_a_block_with_other_settings(void) {
  scan_and_advance(1);
  write_header_with_other_settings(1);
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, 0, 0));
  TEST_ASSERT_EQUAL_UINT32(2, ring.newest.block);
}

static void test_chip_with_only_unsupported_blocks_is_left_alone(void) {
  for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
    write_unsupported_header(block, 1 + block);
  }
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
  TEST_ASSERT_EQUAL_UINT32(SPEIZ_RING_NO_BLOCK, ring.newest.block);
  TEST_ASSERT_EQUAL_INT(-1, speiz_ring_advance(&ring, 1, 0, 0));
  TEST_ASSERT_EQUAL_UINT32(0, ram.erase_calls);
}

static void test_power_cut_at_every_step_of_advance(void) {
  const uint32_t steps = 1 + SPEIZ_BLOCK_HEADER_SIZE / 4;

  for (uint32_t filled = 0; filled <= 2 * BLOCK_COUNT; filled++) {
    for (uint32_t cut = 0; cut < steps; cut++) {
      setUp();
      scan_and_advance(filled);
      speiz_ring_t before = ring;
      uint32_t used_before = used_blocks();
      bool erased_oldest = filled >= BLOCK_COUNT && cut > 0;

      speiz_flash_ram_cut_power_after(&ram, cut);
      TEST_ASSERT_EQUAL_INT(SPEIZ_RING_WRITE_FAILED, speiz_ring_advance(&ring, 2, 0, 0));
      speiz_flash_ram_power_on(&ram);

      speiz_ring_t interrupted = ring;
      TEST_ASSERT_EQUAL_INT(0, speiz_ring_scan(&ring, &flash));
      TEST_ASSERT_EQUAL_UINT32(used_before - (erased_oldest ? 1 : 0), used_blocks());
      TEST_ASSERT_EQUAL_UINT32(before.newest.block, ring.newest.block);
      TEST_ASSERT_EQUAL_HEX32(before.next_seq, ring.next_seq);

      ring = cut % 2 ? interrupted : ring;
      TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 2, 0, 0));
      TEST_ASSERT_EQUAL_HEX32(before.next_seq + (cut % 2 ? 2 : 1), ring.next_seq);
      expect_same_as_a_fresh_scan();
    }
  }
}

static void test_read_error_at_every_step_of_advance(void) {
  uint32_t failures = 0;

  for (uint32_t corrupt = 0; corrupt < 1u << BLOCK_COUNT; corrupt++) {
    for (uint32_t failing = 0;; failing++) {
      setUp();
      scan_and_advance(BLOCK_COUNT + 2);
      corrupt_blocks_and_scan(corrupt);

      speiz_ring_t before = ring;
      uint32_t erase_calls = ram.erase_calls;
      speiz_flash_ram_fail_read_after(&ram, failing);
      int result = speiz_ring_advance(&ring, 1, 0, 0);
      if (result == 0) {
        break;
      }
      failures++;
      TEST_ASSERT_EQUAL_INT(-1, result);
      TEST_ASSERT_EQUAL_UINT32(before.next_seq, ring.next_seq);
      if (ram.erase_calls == erase_calls) {
        expect_same_as_a_fresh_scan();
      }
      TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, 0, 0));
      TEST_ASSERT_EQUAL_UINT32((before.tried_block + 1) % BLOCK_COUNT, ring.newest.block);
      expect_same_as_a_fresh_scan();
    }
  }
  TEST_ASSERT_GREATER_THAN_UINT32(1u << BLOCK_COUNT, failures);
}

static void test_broken_block_is_skipped_every_time_around(void) {
  for (int fault = SPEIZ_FLASH_RAM_ERASE_FAILS; fault <= SPEIZ_FLASH_RAM_PROG_STORES_A_WRONG_BIT;
       fault++) {
    for (uint32_t broken = 0; broken < BLOCK_COUNT; broken++) {
      setUp();
      scan_and_advance(BLOCK_COUNT);
      speiz_flash_ram_break_blocks(&ram, 1u << broken, (speiz_flash_ram_fault_t)fault);

      for (uint32_t i = 0; i < 5 * BLOCK_COUNT; i++) {
        bool on_broken = (ring.tried_block + 1) % BLOCK_COUNT == broken;
        TEST_ASSERT_EQUAL_INT(on_broken ? SPEIZ_RING_WRITE_FAILED : 0,
                              speiz_ring_advance(&ring, 1, 0, 0));
        if (on_broken) {
          continue;
        }
        TEST_ASSERT_TRUE(ring.newest.block != broken);
        expect_same_as_a_fresh_scan();
      }
    }
  }
}

static int (*ram_prog)(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len);

static int prog_then_report_an_error(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                     uint32_t len) {
  ram_prog(ctx, block, off, buf, len);
  return -1;
}

static void test_number_of_a_failed_block_is_not_used_again(void) {
  scan_and_advance(1);
  ram_prog = flash.prog;
  flash.prog = prog_then_report_an_error;
  TEST_ASSERT_EQUAL_INT(SPEIZ_RING_WRITE_FAILED, speiz_ring_advance(&ring, 1, 0, 0));
  flash.prog = ram_prog;
  TEST_ASSERT_EQUAL_INT(0, speiz_ring_advance(&ring, 1, 0, 0));
  TEST_ASSERT_EQUAL_UINT32(2, ring.newest.block);
  expect_same_as_a_fresh_scan();
}

static int ignore_erase(void *ctx, uint32_t block) {
  (void)ctx;
  (void)block;
  return 0;
}

static int ignore_prog(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  (void)ctx;
  (void)block;
  (void)off;
  (void)buf;
  (void)len;
  return 0;
}

static void test_write_protected_flash_is_noticed(void) {
  scan_and_advance(BLOCK_COUNT);
  flash.erase = ignore_erase;
  flash.prog = ignore_prog;
  TEST_ASSERT_EQUAL_INT(SPEIZ_RING_WRITE_FAILED, speiz_ring_advance(&ring, 1, 0, 0));
  TEST_ASSERT_EQUAL_UINT32(BLOCK_COUNT - 1, ring.newest.block);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_empty_chip_has_no_used_blocks);
  RUN_TEST(test_single_block_is_both_oldest_and_newest);
  RUN_TEST(test_partly_filled_ring);
  RUN_TEST(test_ring_that_has_started_overwriting);
  RUN_TEST(test_every_position_also_when_the_counter_wraps);
  RUN_TEST(test_newer_means_less_than_half_the_number_range_ahead);
  RUN_TEST(test_torn_newest_header_falls_back_to_the_block_before);
  RUN_TEST(test_corrupt_block_in_the_middle_is_skipped);
  RUN_TEST(test_unsupported_block_is_not_used);
  RUN_TEST(test_scan_only_reads);
  RUN_TEST(test_read_error_is_reported);
  RUN_TEST(test_unusable_flash_settings_are_refused);
  RUN_TEST(test_smallest_flash_settings_work);
  RUN_TEST(test_first_advance_starts_at_block_0);
  RUN_TEST(test_going_around_the_ring_matches_a_fresh_scan);
  RUN_TEST(test_advance_across_the_counter_wrap);
  RUN_TEST(test_advance_with_corrupt_blocks_anywhere);
  RUN_TEST(test_advance_never_erases_unsupported_blocks);
  RUN_TEST(test_protected_block_is_never_erased);
  RUN_TEST(test_blocks_are_read_in_the_order_of_their_numbers);
  RUN_TEST(test_blocks_can_be_in_any_order_on_the_chip);
  RUN_TEST(test_reading_ends_even_if_every_number_is_newer_than_another);
  RUN_TEST(test_reading_continues_after_a_read_error_in_a_header);
  RUN_TEST(test_one_block_with_other_settings_is_enough_to_refuse_the_flash);
  RUN_TEST(test_advance_never_erases_a_block_with_other_settings);
  RUN_TEST(test_chip_with_only_unsupported_blocks_is_left_alone);
  RUN_TEST(test_power_cut_at_every_step_of_advance);
  RUN_TEST(test_read_error_at_every_step_of_advance);
  RUN_TEST(test_broken_block_is_skipped_every_time_around);
  RUN_TEST(test_number_of_a_failed_block_is_not_used_again);
  RUN_TEST(test_write_protected_flash_is_noticed);
  return UNITY_END();
}
