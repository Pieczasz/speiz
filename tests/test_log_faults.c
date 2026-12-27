/* SPDX-License-Identifier: MIT */
/* Damaged data, power cuts, read errors and broken blocks. */
#include "log_helpers.h"
#include "random.h"

#include <string.h>

#define ALL_BLOCKS UINT32_MAX

void setUp(void) { new_chip(BLOCK_COUNT, 4); }
void tearDown(void) {}

static uint8_t *payload_on_flash(uint32_t number) {
  speiz_reader_t reader;
  speiz_reader_init(&reader, &flash);
  do {
    TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
  } while (reader.chunk.first_time != number);
  return memory + reader.place.block * BLOCK_SIZE + reader.chunk.payload_off;
}

static void expect_no_gaps(void) {
  for (uint32_t i = 1; i < after.chunks; i++) {
    TEST_ASSERT_EQUAL_UINT32(after.number[i - 1] + 1, after.number[i]);
  }
}

static void expect_ascending_numbers(void) {
  for (uint32_t i = 1; i < after.chunks; i++) {
    TEST_ASSERT_GREATER_THAN_UINT32(after.number[i - 1], after.number[i]);
  }
}

/* Of everything in `before`, at least the newest block is still there. */
static void expect_only_the_oldest_blocks_are_lost(uint32_t max_blocks) {
  read_all(&after);
  uint32_t lost = before.chunks - after.chunks;
  uint32_t lost_blocks = 0;

  TEST_ASSERT_LESS_THAN_UINT32(before.chunks, lost);
  TEST_ASSERT_EQUAL_UINT32_ARRAY(before.number + lost, after.number, after.chunks);
  for (uint32_t i = 0; i < lost; i++) {
    lost_blocks += before.block[i] != before.block[i + 1];
  }
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(max_blocks, lost_blocks);
  TEST_ASSERT_TRUE(lost == 0 || before.block[lost - 1] != before.block[lost]);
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

/* ---------------------------------------------------------------- damaged data */

static void test_damaged_chunk_loses_only_that_chunk(void) {
  open_log();
  save_range(1, 5);
  uint8_t *payload = payload_on_flash(2);
  uint8_t *payload_size = payload - 2;

  *payload ^= 1;
  EXPECT_CHUNKS(1, 3, 4, 5);
  *payload ^= 1;
  *payload_size ^= 1;
  EXPECT_CHUNKS(1, 3, 4, 5);
}

static void test_boots_after_a_damaged_chunk_still_count(void) {
  for (uint32_t number = 1; number <= 3; number++) {
    open_log();
    save(number);
  }
  *payload_on_flash(1) ^= 1;
  open_log();
  TEST_ASSERT_EQUAL_UINT32(4, log_.boot_id);
}

static void test_block_is_continued_behind_anything_unexpected(void) {
  for (uint32_t off = SPEIZ_BLOCK_HEADER_SIZE; off < BLOCK_SIZE; off++) {
    new_chip(BLOCK_COUNT, 1);
    open_log();
    save_range(1, 3);
    uint32_t end = log_.write_off;
    bool in_a_chunk = off < end;

    memory[off] ^= 0x10;
    open_log();
    TEST_ASSERT_EQUAL_UINT32(in_a_chunk ? end : off + 1, log_.write_off);
    save(4);
    TEST_ASSERT_EQUAL_UINT32(4, newest_chunk());
    TEST_ASSERT_EQUAL_UINT32(in_a_chunk ? 3 : 4, after.chunks);
  }
}

static void test_damaged_block_headers_lose_only_their_blocks(void) {
  for (uint32_t damaged = 0; damaged < 1u << BLOCK_COUNT; damaged++) {
    setUp();
    open_log();
    save_range(1, 20);
    read_all(&before);

    uint32_t left = 0;
    for (uint32_t i = 0; i < before.chunks; i++) {
      left += (damaged >> before.block[i] & 1) == 0;
    }
    for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
      memory[block * BLOCK_SIZE] ^= (uint8_t)(damaged >> block & 1);
    }
    open_log();
    read_all(&after);
    TEST_ASSERT_EQUAL_UINT32(left, after.chunks);

    save_range(21, 60);
    read_all(&after);
    TEST_ASSERT_EQUAL_UINT32(BLOCK_COUNT, after.blocks);
  }
}

/* ---------------------------------------------------------------- power cuts */

static void restart(void) {
  speiz_flash_ram_power_on(&ram);
  open_log();
}

static void cut_power_at_every_step(uint32_t filled, uint16_t prog_size, bool reopen) {
  for (uint32_t cut = 0;; cut++) {
    new_chip(BLOCK_COUNT, prog_size);
    open_log();
    save_range(1, filled);
    read_all(&before);
    uint32_t erase_calls = ram.erase_calls;

    speiz_flash_ram_cut_power_after(&ram, cut);
    if (append(filled + 1) == 0) {
      return;
    }
    bool erased_a_used_block = before.blocks == BLOCK_COUNT && ram.erase_calls > erase_calls;
    speiz_flash_ram_power_on(&ram);
    if (reopen) {
      open_log();
    }
    expect_only_the_oldest_blocks_are_lost(erased_a_used_block ? 1 : 0);
    save(filled + 1);
    TEST_ASSERT_EQUAL_UINT32(filled + 1, newest_chunk());
  }
}

static void test_power_cut_at_every_step_loses_no_saved_chunk(void) {
  for (uint32_t filled = 1; filled <= 30; filled++) {
    cut_power_at_every_step(filled, 8, true);
    cut_power_at_every_step(filled, 8, false);
  }
  cut_power_at_every_step(3, 1, true);
  cut_power_at_every_step(17, 1, true);
}

static void cut_power_before_the_first_chunk_of_a_block(uint32_t number) {
  log_.write_off = BLOCK_SIZE;
  speiz_flash_ram_cut_power_after(&ram, 1 + SPEIZ_BLOCK_HEADER_SIZE / 4);
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(number));
  speiz_flash_ram_power_on(&ram);
}

static void test_block_without_a_chunk_is_continued(void) {
  open_log();
  save_range(1, 2);
  cut_power_before_the_first_chunk_of_a_block(3);
  uint32_t erase_calls = ram.erase_calls;
  open_log();
  TEST_ASSERT_EQUAL_UINT32(0, log_.newest_block);
  TEST_ASSERT_EQUAL_UINT32(1, log_.current.block);
  save(3);
  TEST_ASSERT_EQUAL_UINT32(1, log_.newest_block);
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
  EXPECT_CHUNKS(1, 2, 3);
}

static uint32_t units_until_cut;

static int cut_power_during_a_chunk(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                    uint32_t len) {
  if (off >= SPEIZ_BLOCK_HEADER_SIZE && off == log_.write_off) {
    speiz_flash_ram_cut_power_after(&ram, units_until_cut);
  }
  return prog_only_if_erased(ctx, block, off, buf, len);
}

static void cut_power_30_times_in_a_row(uint32_t block_count, uint32_t filled) {
  const uint32_t large_chunk = 55;

  new_chip(block_count, 8);
  open_log();
  save_range(1, filled);
  read_all(&before);

  flash.prog = cut_power_during_a_chunk;
  for (uint32_t i = 0; i < 30; i++) {
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(large_chunk));
    restart();
  }
  flash.prog = prog_only_if_erased;

  expect_only_the_oldest_blocks_are_lost(1);
  save(large_chunk);
  TEST_ASSERT_EQUAL_UINT32(large_chunk, newest_chunk());
}

static void test_power_cuts_during_the_same_chunk_keep_the_history(void) {
  for (uint32_t block_count = 2; block_count <= MAX_BLOCK_COUNT; block_count += 3) {
    for (uint32_t filled = 41; filled <= 50; filled += 3) {
      for (units_until_cut = 0; units_until_cut < 8; units_until_cut++) {
        cut_power_30_times_in_a_row(block_count, filled);
      }
    }
  }
}

/* A device with an empty battery can restart thousands of times. */
static void test_power_cuts_in_a_new_block_do_not_wear_it_out(void) {
  new_chip(BLOCK_COUNT, 8);
  open_log();
  save_range(1, 6); /* now block 0 is full */
  uint32_t erase_calls = ram.erase_calls;

  units_until_cut = 2;
  flash.prog = cut_power_during_a_chunk;
  for (uint32_t i = 0; i < 100; i++) {
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(55));
    restart();
  }
  /* Behind 10 damaged places of 2 units there is no room for the whole chunk anymore. */
  TEST_ASSERT_EQUAL_UINT32(10, ram.erase_calls - erase_calls);

  flash.prog = prog_only_if_erased;
  save(55);
  EXPECT_CHUNKS(1, 2, 3, 4, 5, 6, 55);
}

static int (*ram_erase)(void *ctx, uint32_t block);
static uint32_t erased_block;

static int remember_erased_block(void *ctx, uint32_t block) {
  if (ram.powered) {
    erased_block = block;
  }
  return ram_erase(ctx, block);
}

static bool is_readable(uint32_t number) {
  for (uint32_t i = 0; i < after.chunks; i++) {
    if (after.number[i] == number) {
      return true;
    }
  }
  return false;
}

static void tear_100_writes(uint16_t prog_size, uint32_t seed) {
  new_chip(BLOCK_COUNT, prog_size);
  ram_erase = flash.erase;
  flash.erase = remember_erased_block;
  speiz_flash_ram_tear_on_cut(&ram, seed);
  random_state = seed;
  open_log();

  uint32_t number = 1;
  for (uint32_t cut = 0; cut < 100; cut++) {
    speiz_flash_ram_cut_power_after(&ram, next_random() % (400u / prog_size));
    do {
      read_all(&before);
      erased_block = UINT32_MAX;
    } while (append(number++) == 0);

    restart();
    read_all(&after);
    expect_ascending_numbers();
    for (uint32_t i = 0; i < before.chunks; i++) {
      TEST_ASSERT_TRUE(before.block[i] == erased_block || is_readable(before.number[i]));
    }
  }
}

static void test_many_torn_writes_in_a_row_lose_no_saved_chunk(void) {
  for (uint32_t seed = 1; seed <= 4; seed++) {
    tear_100_writes(1, seed);
    tear_100_writes(8, seed);
    tear_100_writes(32, seed);
  }
}

static uint8_t first_byte;

static int keep_first_byte(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  (void)ctx;
  (void)block;
  (void)len;
  if (off == log_.write_off) {
    first_byte = *(const uint8_t *)buf;
  }
  return 0;
}

static uint8_t first_byte_on_flash(uint32_t number) {
  uint8_t payload[MAX_PAYLOAD];
  speiz_chunk_header_t header = make_chunk(number, payload);
  speiz_flash_t without_effect = flash;

  without_effect.prog = keep_first_byte;
  header.boot_id = log_.boot_id;
  TEST_ASSERT_TRUE(
      speiz_chunk_write(&without_effect, &log_.current, log_.write_off, &header, payload));
  return first_byte;
}

static const uint32_t TORN = 48; /* 33 bytes, so usually its last byte is alone in a unit */
static const uint32_t SAME_PAYLOAD =
    256 * MAX_PAYLOAD; /* chunk n + SAME_PAYLOAD has the same as n */

/* The power fails before the last byte of TORN, and the next chunk happens to start with this byte.
 * So TORN becomes valid after all, and a reader continues behind it, inside of the next chunk. The
 * number of that chunk is TORN plus a multiple of `step`. */
static uint32_t save_a_chunk_that_completes_a_torn_one(uint32_t step) {
  const uint8_t last_byte = payload_byte(TORN, payload_size_of(TORN) - 1u);
  uint32_t next = TORN + step;

  units_until_cut = 32u / flash.prog_size;
  flash.prog = cut_power_during_a_chunk;
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(TORN));
  flash.prog = prog_only_if_erased;
  restart();
  TEST_ASSERT_LESS_THAN_UINT32(TORN, newest_chunk());

  while (first_byte_on_flash(next) != last_byte || payload_size_of(next) > payload_size_of(TORN)) {
    next += step;
  }
  save(next);
  return next;
}

static void test_chunk_that_completes_the_one_before_it_is_not_lost(void) {
  for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
    for (uint32_t step = 1; step <= SAME_PAYLOAD; step += SAME_PAYLOAD - 1) {
      new_chip(BLOCK_COUNT, prog_size);
      open_log();
      save(1);
      uint32_t next = save_a_chunk_that_completes_a_torn_one(step);
      EXPECT_CHUNKS(1, TORN, next);
    }
  }
}

/* Nothing in the new block was ever saved, so it is erased again, and no older block. */
static void test_chunk_that_completes_the_first_one_of_a_block_costs_no_history(void) {
  for (uint16_t prog_size = 1; prog_size <= 32; prog_size *= 2) {
    new_chip(BLOCK_COUNT, prog_size);
    open_log();
    save(1);
    save_in_new_block(2);
    save_in_new_block(3);
    log_.write_off = BLOCK_SIZE;
    uint32_t next = save_a_chunk_that_completes_a_torn_one(1);
    EXPECT_CHUNKS(1, 2, 3, next);
  }
}

/* ---------------------------------------------------------------- read errors */

/* The chunk is written, but reading it back fails. So it is saved again in the next block. */
static void save_twice(uint32_t number) {
  speiz_flash_ram_fail_read_after(&ram, 0);
  save(number);
}

static void expect_every_read_error_is_reported(void) {
  for (uint32_t reads = 0;; reads++) {
    speiz_flash_ram_fail_read_after(&ram, reads);
    int result = speiz_log_open(&log_, &flash);
    if (ram.read_error_armed) {
      TEST_ASSERT_EQUAL_INT(0, result);
      break;
    }
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, result);
  }
}

static void test_opening_reports_every_read_error(void) {
  new_chip(MAX_BLOCK_COUNT, 4);
  open_log();
  save_range(1, 50);
  expect_every_read_error_is_reported();
  cut_power_before_the_first_chunk_of_a_block(51);
  expect_every_read_error_is_reported();
}

static void expect_nothing_is_written(int error) {
  uint32_t erase_calls = ram.erase_calls;
  uint32_t prog_calls = ram.prog_calls;

  TEST_ASSERT_EQUAL_INT(error, speiz_log_open(&log_, &flash));
  TEST_ASSERT_EQUAL_INT(error, append(21));
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
  TEST_ASSERT_EQUAL_UINT32(prog_calls, ram.prog_calls);
}

static void test_nothing_is_written_with_wrong_settings(void) {
  open_log();
  save_range(1, 20);
  flash.prog_size = 8; /* another setting than before */
  expect_nothing_is_written(SPEIZ_ERROR_FORMAT);
  flash.prog_size = 0;
  expect_nothing_is_written(SPEIZ_ERROR_USAGE);
}

/* Everything up to `last` must still be there, only the oldest chunks may be gone. */
static void save_behind(uint32_t last) {
  save(last + 1);
  TEST_ASSERT_EQUAL_UINT32(last + 1, newest_chunk());
  TEST_ASSERT_GREATER_THAN_UINT32(1, after.chunks);
  TEST_ASSERT_EQUAL_UINT32(last, after.number[after.chunks - 2]);
}

static void test_log_opens_itself_if_opening_failed(void) {
  for (uint32_t filled = 1; filled <= 30; filled++) {
    for (uint32_t reads = 0;; reads++) {
      setUp();
      open_log();
      save_range(1, filled);
      speiz_flash_ram_fail_read_after(&ram, reads);
      if (speiz_log_open(&log_, &flash) == 0) {
        break;
      }
      save_behind(filled);
      TEST_ASSERT_EQUAL_UINT32(2, after.boot[after.chunks - 1]);
    }
    TEST_ASSERT_TRUE(ram.read_error_armed);
  }
}

static void test_saving_goes_on_as_soon_as_the_chip_answers_again(void) {
  open_log();
  save_range(1, 20);
  uint32_t erase_calls = ram.erase_calls;

  speiz_flash_ram_cut_power_after(&ram, 0);
  for (uint32_t i = 0; i < 100; i++) {
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(21));
  }
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);

  speiz_flash_ram_power_on(&ram);
  save_behind(20);
}

static int (*ram_read)(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len);
static uint32_t missed_blocks; /* bit n is set: block n looks erased, and there is no error */

static int read_nothing_from_missed_blocks(void *ctx, uint32_t block, uint32_t off, void *buf,
                                           uint32_t len) {
  int result = ram_read(ctx, block, off, buf, len);
  if ((missed_blocks >> block & 1u) != 0) {
    memset(buf, 0xFF, len);
  }
  return result;
}

static void miss_blocks_while_opening(uint32_t blocks) {
  missed_blocks = blocks;
  ram_read = flash.read;
  flash.read = read_nothing_from_missed_blocks;
  open_log();
  flash.read = ram_read;
}

/* A chip that is not ready yet can look erased. */
static void test_newest_block_stays_if_opening_has_missed_it(void) {
  for (uint32_t missed = 1; missed <= (1u << BLOCK_COUNT) - 1; missed++) {
    setUp();
    open_log();
    save_range(1, 20);
    bool newest_is_missed = (missed >> log_.newest_block & 1u) != 0;
    read_all(&before);

    miss_blocks_while_opening(missed);
    bool looks_empty = log_.newest_seq == 0; /* then it is opened again before anything else */
    log_.write_off = BLOCK_SIZE;
    if (newest_is_missed && !looks_empty) {
      TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(21));
      expect_only_the_oldest_blocks_are_lost(0);
    }
    save_behind(20);
  }
}

/* Returns false if the log knows everything before the chip stops answering. */
static bool stop_answering_while_opening(uint32_t filled, uint32_t reads, uint32_t failed_saves) {
  setUp();
  open_log();
  save_range(1, filled);
  uint32_t newest_seq = log_.newest_seq;
  uint32_t write_off = log_.write_off;

  speiz_flash_ram_go_silent_after(&ram, reads);
  if (speiz_log_open(&log_, &flash) == 0 && log_.newest_seq != 0) {
    TEST_ASSERT_EQUAL_UINT32(newest_seq, log_.newest_seq);
    TEST_ASSERT_EQUAL_UINT32(write_off, log_.write_off);
    return false;
  }
  for (uint32_t i = 0; i < failed_saves; i++) {
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(filled + 1));
  }
  ram.silence_armed = false;
  save_behind(filled);
  TEST_ASSERT_EQUAL_UINT32(2, after.boot[after.chunks - 1]);
  return true;
}

/* Everything looks erased then, and there is no error. So the log must notice it, or look empty. */
static void test_chip_that_stops_answering_while_opening_loses_nothing(void) {
  for (uint32_t filled = 1; filled <= 30; filled++) {
    for (uint32_t failed_saves = 0; failed_saves <= 2; failed_saves++) {
      uint32_t reads = 0;
      while (stop_answering_while_opening(filled, reads, failed_saves)) {
        reads++;
      }
    }
  }
}

static void test_nothing_is_erased_while_the_chip_does_not_answer(void) {
  for (uint32_t filled = 1; filled <= 30; filled++) {
    setUp();
    ram.hears_in_silence = true;
    open_log();
    save_range(1, filled);
    uint32_t erase_calls = ram.erase_calls;

    speiz_flash_ram_go_silent_after(&ram, 0);
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(filled + 1));
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(filled + 1));
    TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
    ram.silence_armed = false;
    save_behind(filled);
  }
}

static void test_block_that_cannot_be_read_is_not_erased(void) {
  open_log();
  save_range(1, 20);
  uint32_t erase_calls = ram.erase_calls;
  log_.write_off = BLOCK_SIZE;
  speiz_flash_ram_fail_read_after(&ram, 0);
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(21));
  TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
  save_behind(20);
}

static void test_damaged_header_of_the_newest_block_does_not_stop_saving(void) {
  for (uint32_t filled = 10; filled <= 40; filled += 10) {
    setUp();
    open_log();
    save_range(1, filled);
    memory[log_.newest_block * BLOCK_SIZE] ^= 1;
    save_range(filled + 1, filled + 20);
    TEST_ASSERT_EQUAL_UINT32(filled + 20, newest_chunk());
  }
}

static void test_start_of_reading_reports_every_read_error(void) {
  speiz_reader_t reader;
  open_log();
  save_range(1, 20);
  for (uint32_t block_seq = 0; block_seq <= log_.newest_seq; block_seq++) {
    for (uint32_t reads = 0;; reads++) {
      speiz_flash_ram_fail_read_after(&ram, reads);
      int found = speiz_reader_start(&reader, &log_, block_seq, 0);
      if (ram.read_error_armed) {
        TEST_ASSERT_EQUAL_INT(1, found);
        break;
      }
      TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, found);
    }
  }
}

static int cut_power_behind_the_chunk(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                      uint32_t len) {
  int result = prog_only_if_erased(ctx, block, off, buf, len);
  ram.powered = off < SPEIZ_BLOCK_HEADER_SIZE;
  return result;
}

/* Its block can still be erased, and then another chunk can get the same block number and place. */
static void test_chunk_that_does_not_count_as_saved_is_not_read(void) {
  speiz_reader_t reader;
  open_log();
  save_range(1, 2);
  log_.write_off = BLOCK_SIZE;
  flash.prog = cut_power_behind_the_chunk;
  TEST_ASSERT_LESS_THAN_UINT16(20, payload_size_of(5)); /* one part */
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(5));
  speiz_flash_ram_power_on(&ram);
  EXPECT_CHUNKS(1, 2, 5);

  TEST_ASSERT_EQUAL_INT(1, speiz_reader_start(&reader, &log_, 0, 0));
  TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
  TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
  TEST_ASSERT_EQUAL_UINT32(2, (uint32_t)reader.chunk.first_time);
  TEST_ASSERT_EQUAL_INT(0, speiz_reader_next(&reader));
  TEST_ASSERT_EQUAL_INT(0, speiz_reader_next(&reader));

  memory[log_.newest_block * BLOCK_SIZE] ^= 1; /* now the other block is the only one */
  TEST_ASSERT_EQUAL_INT(0, speiz_reader_start(&reader, &log_, 0, 0));
  TEST_ASSERT_EQUAL_INT(0, speiz_reader_next(&reader));
}

static uint32_t reads_until_damage;

static int damage_one_read(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  int result = ram_read(ctx, block, off, buf, len);
  if (reads_until_damage > 0 && --reads_until_damage == 0) {
    *(uint8_t *)buf ^= 1;
  }
  return result;
}

/* A block can be missed because of that, so speiz_log_open looks again. */
static void test_damaged_byte_while_opening_costs_no_history(void) {
  for (uint32_t filled = 1; filled <= 30; filled++) {
    uint32_t errors = 0;
    reads_until_damage = 0;
    for (uint32_t reads = 1; reads_until_damage == 0; reads++) {
      setUp();
      open_log();
      save_range(1, filled);
      bool is_only_block = ram.erase_calls == 1;

      reads_until_damage = reads;
      ram_read = flash.read;
      flash.read = damage_one_read;
      errors += speiz_log_open(&log_, &flash) != 0;
      flash.read = ram_read;
      save_behind(filled);
      TEST_ASSERT_EQUAL_UINT32(2, after.boot[after.chunks - 1]);
      /* The last read looks for any block, so a damaged byte only matters if there is just one. */
      TEST_ASSERT_LESS_OR_EQUAL_UINT32(is_only_block, errors);
    }
  }
}

static void test_reading_continues_after_a_read_error(void) {
  open_log();
  save_range(1, 5);
  save_twice(6);
  TEST_ASSERT_EQUAL_UINT32(1, log_.current.block);
  save_range(7, 12);
  read_all(&before);

  for (uint32_t reads = 0; !ram.read_error_armed; reads++) {
    speiz_reader_t reader;
    uint32_t errors = 0;
    uint32_t count = 0;
    int found;

    speiz_reader_init(&reader, &flash);
    speiz_flash_ram_fail_read_after(&ram, reads);
    while ((found = speiz_reader_next(&reader)) != 0) {
      if (found < 0) {
        errors++;
      } else {
        TEST_ASSERT_EQUAL_UINT32(before.number[count], (uint32_t)reader.chunk.first_time);
        count++;
      }
    }
    TEST_ASSERT_EQUAL_UINT32(before.chunks, count);
    TEST_ASSERT_EQUAL_UINT32(ram.read_error_armed ? 0 : 1, errors);
  }
}

static void test_reading_comes_to_an_end_even_if_every_tenth_read_fails(void) {
  speiz_reader_t reader;
  uint32_t errors = 0;
  uint32_t count = 0;
  int found;

  open_log();
  save_range(1, 20);
  read_all(&before);

  speiz_reader_init(&reader, &flash);
  speiz_flash_ram_fail_read_after(&ram, 9);
  while ((found = speiz_reader_next(&reader)) != 0) {
    if (found < 0) {
      speiz_flash_ram_fail_read_after(&ram, 9);
      errors++;
      TEST_ASSERT_LESS_THAN_UINT32(sizeof memory, errors);
    } else {
      TEST_ASSERT_EQUAL_UINT32(before.number[count], (uint32_t)reader.chunk.first_time);
      count++;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(before.chunks, count);
}

static void test_one_read_error_during_append_does_not_stop_saving(void) {
  for (uint32_t block_count = 2; block_count <= BLOCK_COUNT; block_count++) {
    for (uint32_t filled = 1; filled <= 20; filled++) {
      for (uint32_t reads = 0;; reads++) {
        new_chip(block_count, 4);
        open_log();
        save_range(1, filled);

        speiz_flash_ram_fail_read_after(&ram, reads);
        uint32_t newest = append(filled + 1) == 0 ? filled + 1 : filled;
        if (ram.read_error_armed) {
          break;
        }
        TEST_ASSERT_EQUAL_UINT32(newest, newest_chunk());
        save(newest + 1);
        TEST_ASSERT_EQUAL_UINT32(newest + 1, newest_chunk());
        TEST_ASSERT_GREATER_THAN_UINT32(1, after.chunks);
        expect_no_gaps();
      }
    }
  }
}

/* ---------------------------------------------------------------- broken blocks */

static const speiz_flash_ram_fault_t FAULTS[] = {
    SPEIZ_FLASH_RAM_ERASE_FAILS,
    SPEIZ_FLASH_RAM_ERASE_DOES_NOTHING,
    SPEIZ_FLASH_RAM_PROG_FAILS,
    SPEIZ_FLASH_RAM_PROG_STORES_A_WRONG_BIT,
    SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START,
};
#define FAULT_COUNT (sizeof FAULTS / sizeof FAULTS[0])

static void expect_newest_chunks_without_a_gap(uint32_t newest) {
  uint32_t count = newest < 4 ? newest : 4;

  TEST_ASSERT_EQUAL_UINT32(newest, newest_chunk());
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(count, after.chunks);
  TEST_ASSERT_EQUAL_UINT32(newest - count + 1, after.number[after.chunks - count]);
  expect_ascending_numbers();
}

static void save_with_broken_blocks(speiz_flash_ram_fault_t fault, uint32_t broken_blocks,
                                    uint32_t filled, bool strict) {
  new_chip(BLOCK_COUNT, 8);
  ram.strict = strict;
  open_log();
  save_range(1, filled);
  speiz_flash_ram_break_blocks(&ram, broken_blocks, fault);

  for (uint32_t number = filled + 1; number <= filled + 60; number++) {
    save(number);
    expect_newest_chunks_without_a_gap(number);
    if (number % 7 == 0) {
      open_log();
      expect_newest_chunks_without_a_gap(number);
    }
  }
}

static void test_two_good_blocks_are_enough_to_keep_saving(void) {
  for (uint32_t i = 0; i < FAULT_COUNT; i++) {
    for (uint32_t one = 0; one < BLOCK_COUNT; one++) {
      for (uint32_t other = one; other < BLOCK_COUNT; other++) {
        uint32_t broken_blocks = 1u << one | 1u << other;
        save_with_broken_blocks(FAULTS[i], broken_blocks, 0, true);
        save_with_broken_blocks(FAULTS[i], broken_blocks, 17, true);
        save_with_broken_blocks(FAULTS[i], broken_blocks, 17, false);
      }
    }
  }
}

/* Then the block that was started last is broken and has no chunk. */
static void test_restart_between_two_broken_blocks_does_not_stop_saving(void) {
  open_log();
  save(1);
  log_.write_off = BLOCK_SIZE;
  speiz_flash_ram_break_blocks(&ram, 1u << 1 | 1u << 2,
                               SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START);
  speiz_flash_ram_cut_power_after(&ram, 2 * (1 + SPEIZ_BLOCK_HEADER_SIZE / 4));
  TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(2));
  restart();
  TEST_ASSERT_EQUAL_UINT32(2, log_.current.block);
  save(2);
  TEST_ASSERT_EQUAL_UINT32(3, log_.current.block);
  EXPECT_CHUNKS(1, 2);
}

/* The next append finds the same two broken blocks again. */
static void test_read_error_behind_two_broken_blocks_does_not_stop_saving(void) {
  for (uint32_t i = 0; i < FAULT_COUNT; i++) {
    for (uint32_t reads = 0;; reads++) {
      new_chip(MAX_BLOCK_COUNT, 4);
      open_log();
      save(1);
      log_.write_off = BLOCK_SIZE;
      speiz_flash_ram_break_blocks(&ram, 1u << 1 | 1u << 2, FAULTS[i]);

      speiz_flash_ram_fail_read_after(&ram, reads);
      bool saved = append(2) == 0;
      if (ram.read_error_armed) {
        break;
      }
      if (!saved) {
        save(2);
      }
      EXPECT_CHUNKS(1, 2);
    }
  }
}

/* A failed call erases 4 blocks. After n failed calls, the next n / 8 calls do nothing. */
static void test_long_failures_do_not_wear_out_the_flash(void) {
  for (uint32_t filled = 0; filled <= 20; filled += 20) {
    setUp();
    open_log();
    save_range(1, filled);
    uint32_t erase_calls = ram.erase_calls;
    uint32_t next_try = 1;

    speiz_flash_ram_break_blocks(&ram, ALL_BLOCKS, SPEIZ_FLASH_RAM_PROG_FAILS);
    for (uint32_t call = 1; call <= 1000; call++) {
      if (call == next_try) {
        erase_calls += SPEIZ_LOG_MAX_FAILED_BLOCKS;
        next_try += 1 + call / 8;
      }
      TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(filled + 1));
      TEST_ASSERT_EQUAL_UINT32(erase_calls, ram.erase_calls);
    }

    speiz_flash_ram_break_blocks(&ram, 0, SPEIZ_FLASH_RAM_PROG_FAILS);
    for (uint32_t call = 1001; call < next_try; call++) {
      TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(filled + 1));
    }
    save_range(filled + 1, filled + 2);
    TEST_ASSERT_EQUAL_UINT32(filled + 2, newest_chunk());
    TEST_ASSERT_EQUAL_UINT32(1, after.boot[after.chunks - 1]);
  }
}

static void fail_to_save(speiz_flash_ram_fault_t fault, uint32_t block_count, uint32_t filled) {
  new_chip(block_count, 4);
  open_log();
  save_range(1, filled);
  read_all(&before);

  speiz_flash_ram_break_blocks(&ram, ALL_BLOCKS, fault);
  for (uint32_t i = 0; i < 5; i++) {
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(filled + 1));
    expect_only_the_oldest_blocks_are_lost(SPEIZ_LOG_MAX_FAILED_BLOCKS);
    open_log();
    expect_only_the_oldest_blocks_are_lost(SPEIZ_LOG_MAX_FAILED_BLOCKS);
  }

  speiz_flash_ram_break_blocks(&ram, 0, fault);
  save(filled + 1);
  TEST_ASSERT_EQUAL_UINT32(filled + 1, newest_chunk());
  TEST_ASSERT_EQUAL_UINT32(filled, after.number[after.chunks - 2]);
}

static void test_failing_writes_lose_only_the_oldest_blocks(void) {
  for (uint32_t block_count = 2; block_count <= MAX_BLOCK_COUNT; block_count++) {
    for (uint32_t filled = 1; filled <= 50; filled++) {
      fail_to_save(SPEIZ_FLASH_RAM_PROG_FAILS, block_count, filled);
      fail_to_save(SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START, block_count, filled);
    }
  }
}

static void fill_the_only_good_block(uint32_t block_count, uint32_t filled) {
  uint32_t number = filled + 1;

  new_chip(block_count, 4);
  open_log();
  save_range(1, filled);
  speiz_flash_ram_break_blocks(&ram, ~(1u << log_.newest_block), SPEIZ_FLASH_RAM_PROG_FAILS);
  while (append(number) == 0) {
    number++;
    TEST_ASSERT_LESS_THAN_UINT32(filled + 20, number);
  }
  TEST_ASSERT_EQUAL_UINT32(number - 1, newest_chunk());

  speiz_flash_ram_break_blocks(&ram, 0, SPEIZ_FLASH_RAM_PROG_FAILS);
  open_log();
  save(number);
  TEST_ASSERT_EQUAL_UINT32(number, newest_chunk());
  TEST_ASSERT_EQUAL_UINT32(number - 1, after.number[after.chunks - 2]);
}

static void test_newest_block_stays_if_all_others_are_broken(void) {
  for (uint32_t block_count = 2; block_count <= BLOCK_COUNT; block_count++) {
    for (uint32_t filled = 1; filled <= 30; filled++) {
      fill_the_only_good_block(block_count, filled);
    }
  }
}

/* The old header and the old first chunk of a block must not be mistaken for the new ones. */
static void test_write_protected_flash_is_noticed(void) {
  for (uint32_t filled = 17; filled <= 30; filled++) {
    setUp();
    open_log();
    save_range(1, filled);
    read_all(&before);
    flash.erase = ignore_erase;
    flash.prog = ignore_prog;
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(filled + 1));
    expect_only_the_oldest_blocks_are_lost(0);
  }
}

/* The older chunk looked erased when the log was opened, and the flash cannot be written now. */
static void test_older_chunk_in_the_same_place_does_not_count_as_saved(void) {
  TEST_ASSERT_EQUAL_UINT32(payload_size_of(1), payload_size_of(61));
  for (uint32_t older = 1; older <= 61; older += 60) {
    setUp();
    open_log();
    save(older);
    log_.current.off = SPEIZ_BLOCK_HEADER_SIZE;
    log_.write_off = SPEIZ_BLOCK_HEADER_SIZE;
    flash.prog = ignore_prog;
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, append(older == 1 ? 61 : 1));
    EXPECT_CHUNKS(older);
  }
}

static int prog_and_report_an_error(void *ctx, uint32_t block, uint32_t off, const void *buf,
                                    uint32_t len) {
  prog_only_if_erased(ctx, block, off, buf, len);
  return 1;
}

/* For example because the driver does not wait long enough. */
static void test_errors_of_writes_that_worked_make_no_difference(void) {
  static uint8_t expected[sizeof memory];

  open_log();
  save_range(1, 20);
  memcpy(expected, memory, sizeof memory);

  setUp();
  open_log();
  flash.prog = prog_and_report_an_error;
  save_range(1, 20);
  TEST_ASSERT_EQUAL_MEMORY(expected, memory, sizeof memory);
}

static uint32_t bytes_really_erased;

static int erase_only_the_start(void *ctx, uint32_t block) {
  (void)ctx;
  memset(memory + block * BLOCK_SIZE, 0xFF, bytes_really_erased);
  return 0;
}

/* Chunk 3 stays on the flash behind two new chunks that are as large as the old ones. */
static void test_chunks_left_behind_by_a_bad_erase_are_never_read(void) {
  const uint32_t same_size_again = MAX_PAYLOAD;

  open_log();
  save_range(1, 2);
  bytes_really_erased = log_.write_off;
  save(3);
  save_in_new_block(4);
  save_in_new_block(5);
  save_in_new_block(6);

  flash.erase = erase_only_the_start;
  save_in_new_block(1 + same_size_again);
  save(2 + same_size_again);
  TEST_ASSERT_EQUAL_UINT32(0, log_.current.block);
  EXPECT_CHUNKS(4, 5, 6, 1 + same_size_again, 2 + same_size_again);
}

static void test_block_that_cannot_be_erased_keeps_its_chunks(void) {
  ram.strict = false; /* many chips write over old data without an error */
  open_log();
  save_range(1, 2);
  save_in_new_block(3);
  save_in_new_block(4);
  save_in_new_block(5);
  speiz_flash_ram_break_blocks(&ram, 1u << 0 | 1u << 1, SPEIZ_FLASH_RAM_ERASE_FAILS);
  save_in_new_block(6);
  EXPECT_CHUNKS(1, 2, 3, 5, 6);
  open_log();
  EXPECT_CHUNKS(1, 2, 3, 5, 6);
}

static void test_number_of_a_failed_block_is_not_used_again(void) {
  open_log();
  save(1);
  speiz_flash_ram_break_blocks(&ram, 1u << 1, SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START);
  save_in_new_block(2);
  TEST_ASSERT_EQUAL_UINT32(2, log_.current.block);
  TEST_ASSERT_EQUAL_UINT32(3, log_.current.block_header.block_seq);
  EXPECT_CHUNKS(1, 2);
}

/* ---------------------------------------------------------------- chunks that are saved twice */

static void test_chunk_saved_twice_is_read_once(void) {
  open_log();
  save(1);
  open_log();
  save_twice(2);
  TEST_ASSERT_EQUAL_UINT32(1, log_.current.block);
  EXPECT_CHUNKS(1, 2);
  TEST_ASSERT_EQUAL_UINT32(2, after.boot[1]);
}

static void test_equal_chunks_of_different_boots_are_both_read(void) {
  open_log();
  save(1);
  open_log();
  save(1);
  open_log();
  speiz_flash_ram_break_blocks(&ram, 1u << 0, SPEIZ_FLASH_RAM_PROG_FAILS);
  save(1);
  TEST_ASSERT_EQUAL_UINT32(1, log_.current.block);
  EXPECT_CHUNKS(1, 1, 1);
}

/* If the clock stands still, only `second_try` tells a copy from an equal chunk. With the last
 * fault nothing is written the first time, so a second try behind an equal chunk is skipped. */
static void test_equal_chunks_of_one_boot_are_all_read(void) {
  for (uint32_t i = 0; i < FAULT_COUNT - 1; i++) {
    for (uint32_t broken_blocks = 0; broken_blocks <= 1u << 1; broken_blocks += 1u << 1) {
      uint32_t saved = 0;
      setUp();
      open_log();
      speiz_flash_ram_break_blocks(&ram, broken_blocks, FAULTS[i]);
      while (log_.current.block < 2) {
        save(1);
        saved++;
      }
      read_all(&after);
      TEST_ASSERT_EQUAL_UINT32(saved, after.chunks);
    }
  }
}

/* Saves both, and returns how many of them a reader finds. The first one has the payload 100. */
static uint32_t read_two_chunks(speiz_chunk_header_t first, speiz_chunk_header_t second,
                                uint8_t second_payload) {
  const uint8_t payloads[2] = {100, second_payload};

  setUp();
  open_log();
  save(1); /* the first one starts a block, and sets the boot number */
  log_.boot_id = first.boot_id;
  TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log_, &first, &payloads[0]));
  log_.boot_id = second.boot_id;
  log_.second_try = second.second_try;
  TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log_, &second, &payloads[1]));

  speiz_reader_t reader;
  uint32_t found = 0;
  speiz_reader_init(&reader, &flash);
  while (speiz_reader_next(&reader) == 1) {
    found++;
  }
  return found - 1;
}

static void test_only_the_same_chunk_counts_as_a_copy(void) {
  const speiz_chunk_header_t first = {
      .first_time = 9, .boot_id = 9, .samples = 9, .payload_size = 1, .series = 9};
  speiz_chunk_header_t second = first;

  TEST_ASSERT_EQUAL_UINT32(2, read_two_chunks(first, second, 100));
  second.second_try = true;
  TEST_ASSERT_EQUAL_UINT32(1, read_two_chunks(first, second, 100));

  for (uint32_t number = 8; number <= 10; number += 2) {
    speiz_chunk_header_t other = second;
    other.first_time = number;
    TEST_ASSERT_EQUAL_UINT32(2, read_two_chunks(first, other, 100));
    other = second;
    other.boot_id = number;
    TEST_ASSERT_EQUAL_UINT32(2, read_two_chunks(first, other, 100));
    other = second;
    other.samples = (uint16_t)number;
    TEST_ASSERT_EQUAL_UINT32(2, read_two_chunks(first, other, 100));
    other = second;
    other.series = (uint8_t)number;
    TEST_ASSERT_EQUAL_UINT32(2, read_two_chunks(first, other, 100));
  }
  for (uint32_t payload = 0; payload <= UINT8_MAX; payload++) {
    TEST_ASSERT_EQUAL_UINT32(payload == 100 ? 1 : 2,
                             read_two_chunks(first, second, (uint8_t)payload));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_damaged_chunk_loses_only_that_chunk);
  RUN_TEST(test_boots_after_a_damaged_chunk_still_count);
  RUN_TEST(test_block_is_continued_behind_anything_unexpected);
  RUN_TEST(test_damaged_block_headers_lose_only_their_blocks);

  RUN_TEST(test_power_cut_at_every_step_loses_no_saved_chunk);
  RUN_TEST(test_block_without_a_chunk_is_continued);
  RUN_TEST(test_power_cuts_during_the_same_chunk_keep_the_history);
  RUN_TEST(test_power_cuts_in_a_new_block_do_not_wear_it_out);
  RUN_TEST(test_many_torn_writes_in_a_row_lose_no_saved_chunk);
  RUN_TEST(test_chunk_that_completes_the_one_before_it_is_not_lost);
  RUN_TEST(test_chunk_that_completes_the_first_one_of_a_block_costs_no_history);

  RUN_TEST(test_opening_reports_every_read_error);
  RUN_TEST(test_nothing_is_written_with_wrong_settings);
  RUN_TEST(test_log_opens_itself_if_opening_failed);
  RUN_TEST(test_saving_goes_on_as_soon_as_the_chip_answers_again);
  RUN_TEST(test_newest_block_stays_if_opening_has_missed_it);
  RUN_TEST(test_chip_that_stops_answering_while_opening_loses_nothing);
  RUN_TEST(test_nothing_is_erased_while_the_chip_does_not_answer);
  RUN_TEST(test_block_that_cannot_be_read_is_not_erased);
  RUN_TEST(test_damaged_header_of_the_newest_block_does_not_stop_saving);
  RUN_TEST(test_damaged_byte_while_opening_costs_no_history);
  RUN_TEST(test_start_of_reading_reports_every_read_error);
  RUN_TEST(test_chunk_that_does_not_count_as_saved_is_not_read);
  RUN_TEST(test_reading_continues_after_a_read_error);
  RUN_TEST(test_reading_comes_to_an_end_even_if_every_tenth_read_fails);
  RUN_TEST(test_one_read_error_during_append_does_not_stop_saving);

  RUN_TEST(test_two_good_blocks_are_enough_to_keep_saving);
  RUN_TEST(test_restart_between_two_broken_blocks_does_not_stop_saving);
  RUN_TEST(test_read_error_behind_two_broken_blocks_does_not_stop_saving);
  RUN_TEST(test_long_failures_do_not_wear_out_the_flash);
  RUN_TEST(test_failing_writes_lose_only_the_oldest_blocks);
  RUN_TEST(test_newest_block_stays_if_all_others_are_broken);
  RUN_TEST(test_write_protected_flash_is_noticed);
  RUN_TEST(test_older_chunk_in_the_same_place_does_not_count_as_saved);
  RUN_TEST(test_errors_of_writes_that_worked_make_no_difference);
  RUN_TEST(test_chunks_left_behind_by_a_bad_erase_are_never_read);
  RUN_TEST(test_block_that_cannot_be_erased_keeps_its_chunks);
  RUN_TEST(test_number_of_a_failed_block_is_not_used_again);

  RUN_TEST(test_chunk_saved_twice_is_read_once);
  RUN_TEST(test_equal_chunks_of_different_boots_are_both_read);
  RUN_TEST(test_equal_chunks_of_one_boot_are_all_read);
  RUN_TEST(test_only_the_same_chunk_counts_as_a_copy);
  return UNITY_END();
}
