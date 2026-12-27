/* SPDX-License-Identifier: MIT */
/* Ten years in a few seconds: two sensors, a sample every minute, an upload and a restart every
 * day. */
#include "flash_ram.h"
#include "sensors.h"
#include "speiz.h"

#include <assert.h>
#include <stdio.h>

#define MINUTES_PER_DAY (24u * 60u)
#define DAYS (10u * 365u)
#define MAX_ERASES 1128u /* of every block, that is 1.76 bytes per sample */

static uint8_t chip[BLOCK_COUNT * BLOCK_SIZE];
static uint32_t erases[BLOCK_COUNT];
static int (*ram_erase)(void *ctx, uint32_t block);
static uint64_t uploaded_until[SENSOR_COUNT];

static int count_and_erase(void *ctx, uint32_t block) {
  erases[block]++;
  return ram_erase(ctx, block);
}

/* The server gets every sample once, in the right order. */
static void upload(const speiz_t *history) {
  static uint64_t last_id;
  speiz_sample_t samples[64];
  int count;

  while ((count = speiz_read(history, last_id, samples, 64)) > 0) {
    for (int i = 0; i < count; i++) {
      assert(samples[i].series < SENSOR_COUNT);
      assert(samples[i].time == uploaded_until[samples[i].series]);
      assert(samples[i].value == value_at(samples[i].series, samples[i].time));
      uploaded_until[samples[i].series] += 60;
    }
    last_id = samples[count - 1].id;
  }
  assert(count == 0);
}

int main(void) {
  static uint8_t memory[300];
  static speiz_flash_ram_t ram;
  static speiz_flash_t flash;
  static speiz_t history;
  const speiz_config_t config = {
      .flash = &flash, .memory = memory, .memory_size = sizeof memory, .save_after_time = 15 * 60};
  uint64_t now = 0;

  speiz_flash_ram_init(&ram, &flash, chip, BLOCK_SIZE, BLOCK_COUNT, PROG_SIZE);
  ram.strict = true;
  ram_erase = flash.erase;
  flash.erase = count_and_erase;

  for (uint32_t day = 0; day < DAYS; day++) {
    assert(speiz_open(&history, &config) == 0);
    for (uint32_t minute = 0; minute < MINUTES_PER_DAY; minute++) {
      for (uint32_t sensor = 0; sensor < SENSOR_COUNT; sensor++) {
        uint32_t before = ram.erase_calls;
        assert(speiz_add(&history, sensor, now, value_at(sensor, now)) == 0);
        assert(ram.erase_calls <= before + 1); /* so one call never takes very long */
      }
      now += 60;
    }
    assert(speiz_save(&history) == 0);
    upload(&history);
  }
  for (uint32_t sensor = 0; sensor < SENSOR_COUNT; sensor++) {
    assert(uploaded_until[sensor] == now);
  }
  /* All blocks wear out at the same speed. This also notices a change that needs more flash. */
  for (uint32_t block = 0; block < BLOCK_COUNT; block++) {
    assert(erases[block] <= MAX_ERASES);
  }
  printf("ten years: every sample uploaded once, every block erased at most %u times\n",
         MAX_ERASES);
  return 0;
}
