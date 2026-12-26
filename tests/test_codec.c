/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "random.h"
#include "speiz_codec.h"
#include "speiz_log.h"
#include "speiz_reader.h"
#include "unity.h"

#include <string.h>

#define CAPACITY 600u
#define GUARD 0xA5u

typedef struct {
  uint64_t time;
  int32_t value;
} sample_t;

static uint8_t memory[CAPACITY + 2];
static uint8_t *const payload = memory + 1;
static speiz_encoder_t encoder;
static speiz_decoder_t decoder;
static sample_t samples[SPEIZ_CODEC_MAX_SAMPLES + 1];

void setUp(void) {
  memset(memory, GUARD, sizeof memory);
  random_state = 1;
  speiz_encoder_init(&encoder, payload, CAPACITY);
}
void tearDown(void) {}

static bool add(sample_t sample) { return speiz_encoder_add(&encoder, sample.time, sample.value); }

static void check_reading_returns(const sample_t *expected, uint32_t count, uint16_t size) {
  uint64_t time;
  int32_t value;
  speiz_decoder_init(&decoder, payload, size, encoder.first_time);
  for (uint32_t i = 0; i < count; i++) {
    TEST_ASSERT_EQUAL_INT(1, speiz_decoder_next(&decoder, &time, &value));
    TEST_ASSERT_EQUAL_HEX64(expected[i].time, time);
    TEST_ASSERT_EQUAL_INT32(expected[i].value, value);
  }
  TEST_ASSERT_EQUAL_INT(0, speiz_decoder_next(&decoder, &time, &value));
}

static uint16_t write_and_check(const sample_t *list, uint32_t count) {
  for (uint32_t i = 0; i < count; i++) {
    TEST_ASSERT_TRUE(add(list[i]));
  }
  uint16_t size = speiz_encoder_finish(&encoder);
  check_reading_returns(list, count, size);
  return size;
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
  const uint8_t first[] = {0x07, 0x27, 0x5C, 0x00, 0x62, 0x00, 0x00, 0x00, 0xC0, 0x1B};
  const uint8_t second[] = {0x07, 0x27, 0x5C, 0x20, 0xE2, 0x00, 0x00, 0xC1, 0x1B};

  fill_with_temperatures(1000, 8);
  TEST_ASSERT_EQUAL_UINT16(sizeof first, write_and_check(samples, 8));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(first, payload, sizeof first);

  fill_with_temperatures(1480, 8);
  TEST_ASSERT_EQUAL_UINT16(sizeof second, write_and_check(samples, 8));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(second, payload, sizeof second);
}

static void test_single_sample_survives(void) {
  const int32_t values[] = {0, 1, -1, INT32_MAX, INT32_MIN};
  for (uint32_t i = 0; i < 5; i++) {
    sample_t sample = {UINT64_MAX, values[i]};
    write_and_check(&sample, 1);
  }
}

static void test_nothing_is_left_over_from_the_previous_chunk(void) {
  sample_t sample = {5000, 215};
  uint16_t size = write_and_check(&sample, 1);
  fill_with_temperatures(1000, 10);
  write_and_check(samples, 10);
  TEST_ASSERT_EQUAL_UINT16(size, write_and_check(&sample, 1));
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

static void test_finish_without_samples_returns_nothing(void) {
  TEST_ASSERT_EQUAL_UINT16(0, speiz_encoder_finish(&encoder));
  TEST_ASSERT_TRUE(add((sample_t){5, 5}));
  TEST_ASSERT_NOT_EQUAL_UINT16(0, speiz_encoder_finish(&encoder));
  TEST_ASSERT_EQUAL_UINT16(0, speiz_encoder_finish(&encoder));
}

static void check_needs_new_chunk(sample_t next) {
  const sample_t list[] = {{1000, 20}, {1060, 21}};
  TEST_ASSERT_TRUE(add(list[0]));
  TEST_ASSERT_TRUE(add(list[1]));
  TEST_ASSERT_FALSE(add(next));
  check_reading_returns(list, 2, speiz_encoder_finish(&encoder));
  write_and_check(&next, 1);
}

static void test_wrong_clock_starts_a_new_chunk(void) {
  check_needs_new_chunk((sample_t){1059, 22});
  check_needs_new_chunk((sample_t){0, 22});
  check_needs_new_chunk((sample_t){1060 + (uint64_t)UINT32_MAX + 1, 22});
}

static void test_chunk_holds_at_most_256_samples(void) {
  fill_with_temperatures(0, SPEIZ_CODEC_MAX_SAMPLES + 1);
  for (uint32_t i = 0; i < SPEIZ_CODEC_MAX_SAMPLES; i++) {
    TEST_ASSERT_TRUE(add(samples[i]));
  }
  TEST_ASSERT_FALSE(add(samples[SPEIZ_CODEC_MAX_SAMPLES]));
  check_reading_returns(samples, SPEIZ_CODEC_MAX_SAMPLES, speiz_encoder_finish(&encoder));
}

/* Long runs with extreme jumps in between take the most bits per number, and long runs without them
 * the fewest. */
static uint32_t next_change(uint32_t zeros_in_16) {
  if (next_random() % 16 < zeros_in_16) {
    return 0;
  }
  return next_random() % 2 ? next_random() : 0x80000000u;
}

static void fill_and_check(uint16_t capacity, uint32_t zeros_in_16) {
  uint64_t time = 0;
  uint32_t value = 0;
  uint32_t count = 0;

  memset(memory, GUARD, sizeof memory);
  while (count < SPEIZ_CODEC_MAX_SAMPLES) {
    samples[count] = (sample_t){time, (int32_t)value};
    if (!add(samples[count])) {
      break;
    }
    count++;
    time += next_change(zeros_in_16);
    value += next_change(zeros_in_16);
  }
  TEST_ASSERT_GREATER_THAN_UINT32(1, count);
  uint16_t size = speiz_encoder_finish(&encoder);
  TEST_ASSERT_LESS_OR_EQUAL_UINT16(capacity, size);
  TEST_ASSERT_EQUAL_HEX8(GUARD, memory[0]);
  TEST_ASSERT_EQUAL_HEX8(GUARD, payload[capacity]);
  check_reading_returns(samples, count, size);
}

static void test_every_capacity_is_respected(void) {
  for (uint16_t capacity = SPEIZ_CODEC_MIN_CAPACITY; capacity <= CAPACITY; capacity++) {
    speiz_encoder_init(&encoder, payload, capacity);
    for (uint32_t zeros_in_16 = 0; zeros_in_16 <= 16; zeros_in_16 += 5) {
      fill_and_check(capacity, zeros_in_16);
    }
  }
}

/* An extreme jump of the value and the step, with the longest runs, takes the most bits. */
static void test_room_for_the_largest_sample_is_calculated_exactly(void) {
  const uint64_t max_step = UINT32_MAX;
  const sample_t list[] = {{0, INT32_MIN},
                           {max_step, INT32_MIN},
                           {2 * max_step, INT32_MIN},
                           {2 * max_step + max_step / 2, 0}};
  const uint8_t longest_runs = 15 * 8;
  uint16_t capacity = SPEIZ_CODEC_MIN_CAPACITY;
  uint32_t count = 0;

  while (count < 4) {
    capacity++;
    speiz_encoder_init(&encoder, payload, capacity);
    encoder.value_coder.run_level = encoder.time_coder.run_level = longest_runs;
    count = 0;
    while (count < 4 && add(list[count])) {
      count++;
    }
  }
  uint16_t size = speiz_encoder_finish(&encoder);
  TEST_ASSERT_EQUAL_UINT16(capacity, size);
  check_reading_returns(list, 4, size);
}

static void test_smallest_buffer_takes_two_samples_of_any_size(void) {
  const sample_t list[] = {{0, INT32_MIN}, {UINT32_MAX, 0}};
  speiz_encoder_init(&encoder, payload, SPEIZ_CODEC_MIN_CAPACITY);
  for (uint32_t round = 0; round < 3; round++) {
    write_and_check(list, 2);
    TEST_ASSERT_EQUAL_HEX8(GUARD, payload[SPEIZ_CODEC_MIN_CAPACITY]);
  }
}

static void test_random_series_survive(void) {
  for (uint32_t round = 0; round < 300; round++) {
    uint32_t value_bits = 1 + next_random() % 16;
    uint32_t late_bits = 1 + next_random() % 12;
    uint64_t time = next_random();
    uint32_t value = next_random();
    uint32_t count = 0;
    while (count < SPEIZ_CODEC_MAX_SAMPLES) {
      samples[count] = (sample_t){time, (int32_t)value};
      if (!add(samples[count])) {
        break;
      }
      count++;
      time += 1000 + (next_random() % 4 == 0 ? next_random() >> (32 - late_bits) : 0);
      value += next_random() % 2 ? next_random() >> (32 - value_bits) : 0;
      value -= next_random() % 2 ? next_random() >> (32 - value_bits) : 0;
    }
    check_reading_returns(samples, count, speiz_encoder_finish(&encoder));
  }
}

static void test_payload_with_missing_data_is_noticed(void) {
  uint64_t time = 0;
  int32_t value;
  for (uint32_t i = 0; i < 20; i++) {
    TEST_ASSERT_TRUE(add((sample_t){time, (int32_t)next_random()}));
    time += next_random();
  }
  uint16_t size = speiz_encoder_finish(&encoder);
  payload[0] = 255;

  uint32_t count = 0;
  int result;
  speiz_decoder_init(&decoder, payload, size, 0);
  while ((result = speiz_decoder_next(&decoder, &time, &value)) == 1) {
    count++;
  }
  TEST_ASSERT_EQUAL_INT(-1, result);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(21, count);
  TEST_ASSERT_EQUAL_INT(0, speiz_decoder_next(&decoder, &time, &value));
}

static void test_payload_that_is_one_byte_short_is_noticed(void) {
  uint64_t time;
  int32_t value;
  TEST_ASSERT_TRUE(add((sample_t){0, INT32_MIN}));
  uint16_t size = speiz_encoder_finish(&encoder);
  speiz_decoder_init(&decoder, payload, (uint16_t)(size - 1), 0);
  TEST_ASSERT_EQUAL_INT(-1, speiz_decoder_next(&decoder, &time, &value));
}

static void test_payload_without_samples_is_handled(void) {
  uint64_t time;
  int32_t value;
  TEST_ASSERT_TRUE(add((sample_t){1, 2}));
  speiz_decoder_init(&decoder, payload, speiz_encoder_finish(&encoder), 1); /* never read */
  speiz_decoder_init(&decoder, payload, 0, 0);
  TEST_ASSERT_EQUAL_INT(0, speiz_decoder_next(&decoder, &time, &value));
  speiz_decoder_init(&decoder, payload, 1, 0);
  TEST_ASSERT_EQUAL_INT(-1, speiz_decoder_next(&decoder, &time, &value));
}

static void test_random_bytes_never_break_the_reader(void) {
  for (uint32_t round = 0; round < 1000; round++) {
    uint16_t size = (uint16_t)(next_random() % 65);
    /* The payload ends where the memory ends, so ASan notices a read past it. */
    uint8_t *start = memory + sizeof memory - size;
    uint64_t time;
    int32_t value;
    for (uint32_t i = 0; i < size; i++) {
      start[i] = (uint8_t)next_random();
    }
    speiz_decoder_init(&decoder, start, size, UINT64_MAX);
    uint32_t count = 0;
    while (speiz_decoder_next(&decoder, &time, &value) == 1) {
      count++;
    }
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(SPEIZ_CODEC_MAX_SAMPLES, count);
  }
}

static void test_samples_survive_on_flash(void) {
  static uint8_t flash_memory[2 * 512];
  static uint8_t chunk[SPEIZ_CHUNK_MAX_HEADER_SIZE + 64 + 3]; /* 3 is prog_size - 1 */
  speiz_flash_ram_t ram;
  speiz_flash_t flash;
  speiz_log_t log;
  speiz_reader_t reader;

  speiz_flash_ram_init(&ram, &flash, flash_memory, 512, 2, 4);
  TEST_ASSERT_EQUAL_INT(0, speiz_log_open(&log, &flash, 1));
  speiz_encoder_init(&encoder, chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE, 64);
  fill_with_temperatures(1000, 16);
  for (uint32_t i = 0; i < 16; i++) {
    TEST_ASSERT_TRUE(add(samples[i]));
  }
  speiz_chunk_header_t header = {.payload_size = speiz_encoder_finish(&encoder),
                                 .first_time = encoder.first_time};
  TEST_ASSERT_EQUAL_INT(0, speiz_log_append(&log, &header, chunk));

  speiz_reader_init(&reader, &flash);
  TEST_ASSERT_EQUAL_INT(1, speiz_reader_next(&reader));
  flash.read(flash.ctx, reader.place.block, reader.chunk.payload_off, payload,
             reader.chunk.payload_size);
  encoder.first_time = reader.chunk.first_time;
  check_reading_returns(samples, 16, reader.chunk.payload_size);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_format_stays_the_same);
  RUN_TEST(test_single_sample_survives);
  RUN_TEST(test_nothing_is_left_over_from_the_previous_chunk);
  RUN_TEST(test_extreme_jumps_survive);
  RUN_TEST(test_finish_without_samples_returns_nothing);
  RUN_TEST(test_wrong_clock_starts_a_new_chunk);
  RUN_TEST(test_chunk_holds_at_most_256_samples);
  RUN_TEST(test_every_capacity_is_respected);
  RUN_TEST(test_room_for_the_largest_sample_is_calculated_exactly);
  RUN_TEST(test_smallest_buffer_takes_two_samples_of_any_size);
  RUN_TEST(test_random_series_survive);
  RUN_TEST(test_payload_with_missing_data_is_noticed);
  RUN_TEST(test_payload_that_is_one_byte_short_is_noticed);
  RUN_TEST(test_payload_without_samples_is_handled);
  RUN_TEST(test_random_bytes_never_break_the_reader);
  RUN_TEST(test_samples_survive_on_flash);
  return UNITY_END();
}
