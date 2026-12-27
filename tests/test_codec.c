/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "random.h"
#include "speiz_codec.h"
#include "speiz_log.h"
#include "speiz_reader.h"
#include "unity.h"

#include <string.h>

#define LARGEST_SIZE 560u
#define GUARD 0xA5u
#define NEIGHBOR 0x5Au  /* behind the payload, it belongs to somebody else */
#define PAYLOAD_OFF 33u /* behind the header of the block, and at an odd address */

typedef struct {
  uint64_t time;
  int32_t value;
} sample_t;

/* The encoder writes to RAM and the decoder reads from flash. Here both are the same memory. */
static uint8_t memory[640];
static uint8_t *const payload = memory + PAYLOAD_OFF;
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_encoder_t encoder;
static uint32_t max_size;
static speiz_decoder_t decoder;
static sample_t samples[SPEIZ_CHUNK_MAX_SAMPLES + 1];

void setUp(void) {
  speiz_flash_ram_init(&ram, &flash, memory, sizeof memory, 1, 1);
  memset(memory, GUARD, sizeof memory);
  random_state = 1;
  encoder = (speiz_encoder_t){0};
  max_size = LARGEST_SIZE;
}
void tearDown(void) {}

static bool add(sample_t sample) {
  uint32_t size = speiz_encoder_size(&encoder);
  uint8_t *end = payload + size;
  if (!speiz_encoder_has_room(&encoder, sample.time, max_size)) {
    return false;
  }
  end[0] = NEIGHBOR;
  end[1 + SPEIZ_CODEC_MAX_GROWTH] = GUARD;

  uint32_t growth = speiz_encoder_add(&encoder, payload, end + 1, sample.time, sample.value);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(SPEIZ_CODEC_MAX_GROWTH, growth);
  TEST_ASSERT_EQUAL_UINT32(size + growth, speiz_encoder_size(&encoder));
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(max_size, size + growth);
  TEST_ASSERT_EQUAL_HEX8(NEIGHBOR, end[growth]);
  TEST_ASSERT_EQUAL_HEX8(GUARD, end[1 + SPEIZ_CODEC_MAX_GROWTH]);
  TEST_ASSERT_EQUAL_HEX8(GUARD, payload[-1]);
  return true;
}

static void start_reading(uint32_t size, uint16_t count) {
  const speiz_chunk_header_t chunk = {.first_time = encoder.first_time,
                                      .samples = count,
                                      .payload_size = (uint16_t)size,
                                      .payload_off = PAYLOAD_OFF};
  speiz_decoder_init(&decoder, &flash, 0, &chunk);
}

static void expect_samples(const sample_t *expected, uint32_t count) {
  uint64_t time;
  int32_t value;
  for (uint32_t i = 0; i < count; i++) {
    TEST_ASSERT_EQUAL_INT(1, speiz_decoder_next(&decoder, &time, &value));
    TEST_ASSERT_EQUAL_HEX64(expected[i].time, time);
    TEST_ASSERT_EQUAL_INT32(expected[i].value, value);
  }
  TEST_ASSERT_EQUAL_INT(0, speiz_decoder_next(&decoder, &time, &value));
}

static void check_payload_holds(const sample_t *expected, uint32_t count) {
  TEST_ASSERT_EQUAL_UINT16(count, encoder.samples);
  start_reading(speiz_encoder_size(&encoder), encoder.samples);
  expect_samples(expected, count);
}

static uint32_t write_and_check(const sample_t *list, uint32_t count) {
  speiz_encoder_restart(&encoder);
  for (uint32_t i = 0; i < count; i++) {
    TEST_ASSERT_TRUE(add(list[i]));
  }
  check_payload_holds(list, count);
  return speiz_encoder_size(&encoder);
}

static void fill_with_temperatures(uint64_t first_time, uint32_t count) {
  static const int32_t VALUES[8] = {215, 215, 216, 216, 216, 215, 215, 215};
  for (uint32_t i = 0; i < count; i++) {
    samples[i] = (sample_t){first_time + 60 * i, VALUES[i % 8]};
  }
}

/* The expected bytes were calculated by a separate program. If they change, the format on flash
 * changed: raise SPEIZ_FORMAT_VERSION and correct docs/format.md. */
static void test_format_stays_the_same(void) {
  const uint8_t first[] = {0x27, 0x5C, 0x00, 0x62, 0x00, 0x00, 0x00, 0xC0, 0x1B};
  const uint8_t second[] = {0x27, 0x5C, 0x20, 0xE2, 0x00, 0x00, 0xC1, 0x1B};

  fill_with_temperatures(1000, 8);
  TEST_ASSERT_EQUAL_UINT32(sizeof first, write_and_check(samples, 8));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(first, payload, sizeof first);

  fill_with_temperatures(1480, 8);
  TEST_ASSERT_EQUAL_UINT32(sizeof second, write_and_check(samples, 8));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(second, payload, sizeof second);
}

static void test_payload_is_complete_after_every_sample(void) {
  fill_with_temperatures(1000, 100);
  samples[60].value = INT32_MIN;
  for (uint32_t i = 0; i < 100; i++) {
    TEST_ASSERT_TRUE(add(samples[i]));
    check_payload_holds(samples, i + 1);
  }
}

static void test_payload_can_be_moved_between_samples(void) {
  uint8_t other[100];
  fill_with_temperatures(1000, 100);
  for (uint32_t i = 0; i < 100; i++) {
    uint32_t size = speiz_encoder_size(&encoder);
    memcpy(other, payload, size);
    memset(payload, GUARD, size);
    speiz_encoder_add(&encoder, other, other + size, samples[i].time, samples[i].value);
    memcpy(payload, other, speiz_encoder_size(&encoder));
  }
  check_payload_holds(samples, 100);
}

static void test_single_sample_survives(void) {
  const int32_t values[] = {0, 1, -1, INT32_MAX, INT32_MIN};
  for (uint32_t i = 0; i < 5; i++) {
    sample_t sample = {UINT64_MAX, values[i]};
    write_and_check(&sample, 1);
  }
}

static void test_nothing_is_left_over_from_the_previous_payload(void) {
  sample_t sample = {5000, 215};
  uint32_t size = write_and_check(&sample, 1);
  fill_with_temperatures(1000, 10);
  write_and_check(samples, 10);
  TEST_ASSERT_EQUAL_UINT32(size, write_and_check(&sample, 1));
}

static void test_extreme_jumps_survive(void) {
  const sample_t list[] = {{0, INT32_MIN},
                           {UINT32_MAX, INT32_MAX},
                           {UINT32_MAX, INT32_MIN},
                           {2 * (uint64_t)UINT32_MAX, 0},
                           {2 * (uint64_t)UINT32_MAX + 1, INT32_MIN},
                           {2 * (uint64_t)UINT32_MAX + 1, INT32_MIN}};
  write_and_check(list, 6);
}

static void test_payload_without_samples_is_empty(void) {
  TEST_ASSERT_EQUAL_UINT32(0, speiz_encoder_size(&encoder));
  TEST_ASSERT_TRUE(add((sample_t){5, 5}));
  TEST_ASSERT_NOT_EQUAL_UINT32(0, speiz_encoder_size(&encoder));
  speiz_encoder_restart(&encoder);
  TEST_ASSERT_EQUAL_UINT32(0, speiz_encoder_size(&encoder));
}

static void check_needs_new_chunk(sample_t next) {
  const sample_t list[] = {{1000, 20}, {1060, 21}};
  write_and_check(list, 2);
  TEST_ASSERT_FALSE(add(next));
  check_payload_holds(list, 2);
  write_and_check(&next, 1);
}

static void test_wrong_clock_starts_a_new_chunk(void) {
  check_needs_new_chunk((sample_t){1059, 22});
  check_needs_new_chunk((sample_t){0, 22});
  check_needs_new_chunk((sample_t){1060 + (uint64_t)UINT32_MAX + 1, 22});
}

static void test_chunk_holds_at_most_256_samples(void) {
  fill_with_temperatures(0, SPEIZ_CHUNK_MAX_SAMPLES + 1);
  write_and_check(samples, SPEIZ_CHUNK_MAX_SAMPLES);
  TEST_ASSERT_FALSE(add(samples[SPEIZ_CHUNK_MAX_SAMPLES]));
}

/* Long runs with extreme jumps in between take the most bits per number, and long runs without them
 * the fewest. */
static uint32_t next_change(uint32_t zeros_in_16) {
  if (next_random() % 16 < zeros_in_16) {
    return 0;
  }
  return next_random() % 2 ? next_random() : 0x80000000u;
}

static void fill_and_check(uint32_t zeros_in_16) {
  uint64_t time = 0;
  uint32_t value = 0;
  uint32_t count = 0;

  speiz_encoder_restart(&encoder);
  while (count < SPEIZ_CHUNK_MAX_SAMPLES) {
    samples[count] = (sample_t){time, (int32_t)value};
    if (!add(samples[count])) {
      break;
    }
    count++;
    time += next_change(zeros_in_16);
    value += next_change(zeros_in_16);
  }
  if (count < SPEIZ_CHUNK_MAX_SAMPLES) {
    TEST_ASSERT_GREATER_THAN_UINT32(max_size,
                                    speiz_encoder_size(&encoder) + SPEIZ_CODEC_MAX_GROWTH);
  }
  check_payload_holds(samples, count);
}

static void test_payload_never_exceeds_its_limit(void) {
  for (max_size = SPEIZ_CODEC_MAX_GROWTH; max_size <= LARGEST_SIZE; max_size++) {
    for (uint32_t zeros_in_16 = 0; zeros_in_16 <= 16; zeros_in_16 += 5) {
      fill_and_check(zeros_in_16);
    }
  }
}

/* An extreme jump of the value and the step takes the most bits if the level of the runs is high.
 */
static void test_one_sample_can_add_the_maximum_but_never_more(void) {
  const uint32_t jump = 0x80000000u;
  const sample_t list[] = {{0, 0}, {jump, INT32_MIN}, {jump, 0}};
  uint32_t most = 0;
  for (uint8_t level = 0; level <= 15 * 8; level++) {
    speiz_encoder_restart(&encoder);
    encoder.value_coder.run_level = encoder.time_coder.run_level = level;
    for (uint32_t i = 0; i < 3; i++) {
      uint32_t size = speiz_encoder_size(&encoder);
      TEST_ASSERT_TRUE(add(list[i]));
      uint32_t growth = speiz_encoder_size(&encoder) - size;
      most = growth > most ? growth : most;
    }
    check_payload_holds(list, 3);
  }
  TEST_ASSERT_EQUAL_UINT32(SPEIZ_CODEC_MAX_GROWTH, most);
}

static void test_random_series_survive(void) {
  for (uint32_t round = 0; round < 300; round++) {
    uint32_t value_bits = 1 + next_random() % 16;
    uint32_t late_bits = 1 + next_random() % 12;
    uint64_t time = next_random();
    uint32_t value = next_random();
    uint32_t count = 0;
    speiz_encoder_restart(&encoder);
    while (count < SPEIZ_CHUNK_MAX_SAMPLES) {
      samples[count] = (sample_t){time, (int32_t)value};
      if (!add(samples[count])) {
        break;
      }
      count++;
      time += 1000 + (next_random() % 4 == 0 ? next_random() >> (32 - late_bits) : 0);
      value += next_random() % 2 ? next_random() >> (32 - value_bits) : 0;
      value -= next_random() % 2 ? next_random() >> (32 - value_bits) : 0;
    }
    check_payload_holds(samples, count);
  }
}

static void test_payload_with_too_few_samples_ends_early(void) {
  uint64_t time = 0;
  int32_t value;
  uint32_t count = 0;
  for (uint32_t i = 0; i < 20; i++) {
    TEST_ASSERT_TRUE(add((sample_t){time, (int32_t)next_random()}));
    time += next_random();
  }
  start_reading(speiz_encoder_size(&encoder), SPEIZ_CHUNK_MAX_SAMPLES);
  while (speiz_decoder_next(&decoder, &time, &value) == 1) {
    count++;
  }
  TEST_ASSERT_UINT32_WITHIN(1, 20, count);
  TEST_ASSERT_EQUAL_INT(0, speiz_decoder_next(&decoder, &time, &value));
}

static void test_payload_that_is_too_short_has_no_sample(void) {
  uint64_t time;
  int32_t value;
  TEST_ASSERT_TRUE(add((sample_t){0, INT32_MIN}));
  uint32_t size = speiz_encoder_size(&encoder);
  while (--size > 0) {
    start_reading(size, 1);
    TEST_ASSERT_EQUAL_INT(0, speiz_decoder_next(&decoder, &time, &value));
  }
}

static void test_every_read_error_is_reported(void) {
  uint64_t time;
  int32_t value;
  fill_with_temperatures(1000, 200);
  uint32_t size = write_and_check(samples, 200);

  for (uint32_t reads = 0;; reads++) {
    uint32_t count = 0;
    int result;
    start_reading(size, 200);
    speiz_flash_ram_fail_read_after(&ram, reads);
    while ((result = speiz_decoder_next(&decoder, &time, &value)) == 1) {
      TEST_ASSERT_EQUAL_HEX64(samples[count].time, time);
      TEST_ASSERT_EQUAL_INT32(samples[count].value, value);
      count++;
    }
    if (ram.read_error_armed) {
      TEST_ASSERT_EQUAL_INT(0, result);
      TEST_ASSERT_EQUAL_UINT32(200, count);
      TEST_ASSERT_LESS_OR_EQUAL_UINT32(size / 8 + 3, reads); /* 8 bytes at once, in two lists */
      return;
    }
    TEST_ASSERT_EQUAL_INT(SPEIZ_ERROR_FLASH, result);
  }
}

static void test_random_bytes_never_break_the_reader(void) {
  for (uint32_t round = 0; round < 1000; round++) {
    speiz_chunk_header_t chunk = {.first_time = UINT64_MAX};
    uint64_t time;
    int32_t value;
    uint32_t count = 0;
    int result;

    chunk.samples = (uint16_t)(1 + next_random() % SPEIZ_CHUNK_MAX_SAMPLES);
    chunk.payload_size = (uint16_t)(1 + next_random() % 64);
    /* It ends where the block ends, so the fake flash returns an error if too much is read. */
    chunk.payload_off = (uint32_t)sizeof memory - chunk.payload_size;
    for (uint32_t i = chunk.payload_off; i < sizeof memory; i++) {
      memory[i] = (uint8_t)next_random();
    }
    speiz_decoder_init(&decoder, &flash, 0, &chunk);
    while ((result = speiz_decoder_next(&decoder, &time, &value)) == 1) {
      count++;
    }
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(chunk.samples, count);
  }
}

static void test_samples_survive_on_flash(void) {
  static uint8_t chip[2 * 512];
  speiz_log_t log;
  speiz_reader_t reader;

  speiz_flash_ram_init(&ram, &flash, chip, 512, 2, 4);
  TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log, &flash));
  fill_with_temperatures(1000, 16);
  for (uint32_t i = 0; i < 16; i++) {
    TEST_ASSERT_TRUE(add(samples[i]));
  }
  speiz_chunk_header_t header = {.first_time = encoder.first_time,
                                 .samples = encoder.samples,
                                 .payload_size = (uint16_t)speiz_encoder_size(&encoder)};
  TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log, &header, payload));

  speiz_reader_init(&reader, &flash);
  TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
  speiz_decoder_init(&decoder, &flash, reader.place.block, &reader.chunk);
  expect_samples(samples, 16);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_format_stays_the_same);
  RUN_TEST(test_payload_is_complete_after_every_sample);
  RUN_TEST(test_payload_can_be_moved_between_samples);
  RUN_TEST(test_single_sample_survives);
  RUN_TEST(test_nothing_is_left_over_from_the_previous_payload);
  RUN_TEST(test_extreme_jumps_survive);
  RUN_TEST(test_payload_without_samples_is_empty);
  RUN_TEST(test_wrong_clock_starts_a_new_chunk);
  RUN_TEST(test_chunk_holds_at_most_256_samples);
  RUN_TEST(test_payload_never_exceeds_its_limit);
  RUN_TEST(test_one_sample_can_add_the_maximum_but_never_more);
  RUN_TEST(test_random_series_survive);
  RUN_TEST(test_payload_with_too_few_samples_ends_early);
  RUN_TEST(test_payload_that_is_too_short_has_no_sample);
  RUN_TEST(test_every_read_error_is_reported);
  RUN_TEST(test_random_bytes_never_break_the_reader);
  RUN_TEST(test_samples_survive_on_flash);
  return UNITY_END();
}
