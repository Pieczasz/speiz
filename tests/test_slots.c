/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "random.h"
#include "speiz_slots.h"
#include "unity.h"

#include <string.h>

#define SERIES_COUNT 5u
#define MAX_WAITING 100u
#define MAX_PAYLOAD 200u
#define GUARD 0xA5u

typedef struct {
  uint64_t time;
  int32_t value;
} sample_t;

/* The slots are in RAM and the decoder reads from flash. Here both are the same memory. */
static uint8_t memory[1024];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_slots_t slots;

/* What should wait in the slots. */
static sample_t waiting[SERIES_COUNT][MAX_WAITING];
static uint32_t counts[SERIES_COUNT];

static void start(uint32_t first, uint32_t size) {
  memset(memory, GUARD, sizeof memory);
  memset(counts, 0, sizeof counts);
  slots = (speiz_slots_t){.memory = memory + first, .size = size, .max_payload = MAX_PAYLOAD};
}

void setUp(void) {
  speiz_flash_ram_init(&ram, &flash, memory, sizeof memory, 1, 1);
  random_state = 1;
}
void tearDown(void) {}

static void expect_right_samples(const speiz_slot_t *slot) {
  const speiz_encoder_t *encoder = &slot->encoder;
  const speiz_chunk_header_t chunk = {.first_time = encoder->first_time,
                                      .samples = encoder->samples,
                                      .payload_size = (uint16_t)speiz_encoder_size(encoder),
                                      .payload_off = (uint32_t)(slot->payload - memory)};
  speiz_decoder_t decoder;
  uint64_t time;
  int32_t value;

  TEST_ASSERT_LESS_THAN_UINT8(SERIES_COUNT, encoder->series);
  TEST_ASSERT_EQUAL_UINT16(counts[encoder->series], encoder->samples);
  speiz_decoder_init(&decoder, &flash, 0, &chunk);
  for (uint32_t i = 0; i < encoder->samples; i++) {
    TEST_ASSERT_EQUAL_INT(1, speiz_decoder_next(&decoder, &time, &value));
    TEST_ASSERT_EQUAL_HEX64(waiting[encoder->series][i].time, time);
    TEST_ASSERT_EQUAL_INT32(waiting[encoder->series][i].value, value);
  }
}

/* Every series has at most one slot, and all samples that should wait are there. */
static void check_slots(void) {
  speiz_slot_t slot = {.payload = NULL};
  bool has_slot[SERIES_COUNT] = {false};

  while (speiz_slots_next(&slots, &slot)) {
    expect_right_samples(&slot);
    TEST_ASSERT_FALSE(has_slot[slot.encoder.series]);
    has_slot[slot.encoder.series] = true;
  }
  for (uint32_t series = 0; series < SERIES_COUNT; series++) {
    TEST_ASSERT_TRUE(has_slot[series] || counts[series] == 0);
  }
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(slots.size, slots.used);
  TEST_ASSERT_EQUAL_HEX8(GUARD, slots.memory[-1]);
  TEST_ASSERT_EQUAL_HEX8(GUARD, slots.memory[slots.size]);
}

static void empty(speiz_slot_t *slot) {
  TEST_ASSERT_GREATER_THAN_UINT16(0, slot->encoder.samples);
  expect_right_samples(slot);
  speiz_slots_empty(&slots, slot);
  counts[slot->encoder.series] = 0;
  check_slots();
}

static bool try_to_add(uint32_t series, sample_t sample, speiz_slot_t *slot) {
  if (!speiz_slots_add(&slots, series, sample.time, sample.value, slot)) {
    return false;
  }
  TEST_ASSERT_EQUAL_UINT8(series, slot->encoder.series);
  waiting[series][counts[series]++] = sample;
  return true;
}

static void add(uint32_t series, sample_t sample) {
  speiz_slot_t slot;
  while (!try_to_add(series, sample, &slot)) {
    empty(&slot);
  }
  check_slots();
}

static sample_t noisy(uint32_t i) { return (sample_t){60 * i, (int32_t)next_random()}; }
static sample_t calm(uint32_t i) { return (sample_t){60 * i, 5}; }

static void test_slots_start_empty(void) {
  speiz_slot_t slot = {.payload = NULL};
  start(100, 300);
  TEST_ASSERT_FALSE(speiz_slots_next(&slots, &slot));
}

static void test_a_series_only_takes_what_its_samples_need(void) {
  start(100, 300);
  for (uint32_t i = 0; i < 20; i++) {
    add(0, noisy(i));
    add(1, calm(i));
  }
  TEST_ASSERT_EQUAL_UINT32(20, counts[0]);
  TEST_ASSERT_EQUAL_UINT32(20, counts[1]);
}

static void test_fullest_series_has_to_be_saved_if_the_memory_is_full(void) {
  speiz_slot_t slot;
  uint32_t i = 0;
  start(100, 300);
  add(0, calm(0));
  add(1, noisy(0));
  add(2, calm(0));
  while (try_to_add(1, noisy(i), &slot)) {
    i++;
  }
  TEST_ASSERT_EQUAL_UINT8(1, slot.encoder.series);
  TEST_ASSERT_FALSE(try_to_add(0, calm(1), &slot)); /* the series itself is small */
  TEST_ASSERT_EQUAL_UINT8(1, slot.encoder.series);
  TEST_ASSERT_FALSE(try_to_add(3, calm(1), &slot)); /* it has no slot yet */
  TEST_ASSERT_EQUAL_UINT8(1, slot.encoder.series);
  check_slots();

  empty(&slot);
  TEST_ASSERT_TRUE(try_to_add(3, calm(1), &slot));
  check_slots();
}

static void test_series_has_to_be_saved_if_its_payload_or_its_clock_needs_it(void) {
  speiz_slot_t slot;
  uint32_t i = 0;
  start(100, 900);
  add(0, noisy(100));
  TEST_ASSERT_FALSE(try_to_add(0, noisy(99), &slot)); /* the clock was set back */
  TEST_ASSERT_EQUAL_UINT8(0, slot.encoder.series);

  while (try_to_add(1, noisy(i), &slot)) {
    i++;
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(MAX_PAYLOAD, speiz_encoder_size(&slot.encoder));
  }
  TEST_ASSERT_EQUAL_UINT8(1, slot.encoder.series);
  TEST_ASSERT_LESS_THAN_UINT32(slots.size - 300, slots.used); /* there is enough memory */
  check_slots();
}

static void test_emptied_series_still_knows_its_numbers(void) {
  uint32_t size[2];
  start(100, 300);
  for (uint32_t round = 0; round < 2; round++) {
    speiz_slot_t slot = {.payload = NULL};
    for (uint32_t i = 0; i < 16; i++) {
      add(0, (sample_t){60 * i, (int32_t)(next_random() % 4096)});
    }
    TEST_ASSERT_TRUE(speiz_slots_next(&slots, &slot));
    size[round] = speiz_encoder_size(&slot.encoder);
    empty(&slot);
  }
  TEST_ASSERT_LESS_THAN_UINT32(size[0], size[1]);
}

/* Otherwise a series that stopped would keep its place for ever. */
static void test_new_series_can_have_the_place_of_empty_ones(void) {
  start(100, 2 * SPEIZ_SLOTS_MIN_SIZE);
  for (uint32_t i = 0; i < 50; i++) {
    add(i % SERIES_COUNT, noisy(i));
  }
}

static void test_smallest_memory_works_at_every_address(void) {
  const int32_t values[] = {INT32_MIN, INT32_MAX, 0, -1};
  for (uint32_t shift = 0; shift < 8; shift++) {
    start(100 + shift, SPEIZ_SLOTS_MIN_SIZE);
    for (uint32_t i = 0; i < 100; i++) {
      add(i / 3 % SERIES_COUNT, (sample_t){(uint64_t)i * i << 30, values[i % 4]});
    }
  }
}

static void test_random_samples_of_all_series_come_back(void) {
  for (uint32_t size = SPEIZ_SLOTS_MIN_SIZE; size <= 900; size += 103) {
    start(101, size);
    for (uint32_t i = 0; i < 300; i++) {
      uint32_t series = next_random() % SERIES_COUNT;
      uint32_t bits = 1 + series * 7;
      sample_t sample = {i * 1000 + next_random() % 2000, (int32_t)(next_random() >> (32 - bits))};
      add(series, sample);
      if (counts[series] == MAX_WAITING || next_random() % 64 == 0) {
        speiz_slot_t slot = {.payload = NULL};
        do {
          TEST_ASSERT_TRUE(speiz_slots_next(&slots, &slot));
        } while (slot.encoder.series != series);
        empty(&slot);
      }
    }
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_slots_start_empty);
  RUN_TEST(test_a_series_only_takes_what_its_samples_need);
  RUN_TEST(test_fullest_series_has_to_be_saved_if_the_memory_is_full);
  RUN_TEST(test_series_has_to_be_saved_if_its_payload_or_its_clock_needs_it);
  RUN_TEST(test_emptied_series_still_knows_its_numbers);
  RUN_TEST(test_new_series_can_have_the_place_of_empty_ones);
  RUN_TEST(test_smallest_memory_works_at_every_address);
  RUN_TEST(test_random_samples_of_all_series_come_back);
  return UNITY_END();
}
