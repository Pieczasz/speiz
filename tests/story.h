/* SPDX-License-Identifier: MIT */
/* Plays a story on a simulated device: it adds samples, saves, restarts and loses power, and its
 * flash fails. After every step, the promises of speiz.h must be true. */
#ifndef STORY_H
#define STORY_H

#include "flash_ram.h"
#include "speiz.h"

#include <assert.h>
#include <stddef.h>

#define BLOCK_SIZE SPEIZ_MIN_BLOCK_SIZE
#define MAX_BLOCK_COUNT 8u
#define MIN_MEMORY_SIZE 56u
#define SERIES_COUNT 4u
#define MAX_SAMPLES 300u
#define MIN_STORY_SIZE 3u
#define LOOK_SIZE 7u

typedef struct entry {
  uint64_t id; /* 0 if it was never on the flash */
  uint8_t series;
  bool lost; /* overwritten, gone after a restart, or not taken */
  bool found;
} entry_t;

/* All samples in the order they were added. The number of a sample is its place in this list. */
static entry_t list[MAX_SAMPLES + 1];
static uint32_t list_size;

static uint8_t chip[BLOCK_SIZE * MAX_BLOCK_COUNT];
static uint8_t memory[MIN_MEMORY_SIZE + UINT8_MAX];
static speiz_flash_ram_t ram;
static speiz_flash_t flash;
static speiz_config_t config;
static speiz_t history;
static int (*ram_erase)(void *ctx, uint32_t block);

static uint64_t last_id;
static uint32_t last_boot;
static bool restarted; /* since the last sample was found */

static bool only_chip; /* a power cut does not stop the program */
static bool trouble;   /* the flash can fail, or it did since speiz_save worked the last time */
static bool had_trouble;
static bool erasing_can_fail;
static bool looks_empty; /* the chip did not answer when speiz was opened */

/* The lower half is the number. After every 100 samples the clock jumps, far ahead or back. */
static uint64_t time_of(uint32_t number) { return (uint64_t)(number / 100 % 2) << 40 | number; }

/* Series 0 is always 0, the values of series 3 have 30 random bits. */
static int32_t value_of(uint32_t series, uint32_t number) {
  return (int32_t)((uint64_t)(number * 0x9E3779B9u) >> (32 - 10 * series));
}

/* Nothing but a sample that was added can be on the flash. */
static entry_t *entry_of(const speiz_sample_t *sample) {
  uint32_t number = (uint32_t)sample->time;
  assert(number < list_size && list[number].series == sample->series);
  assert(sample->time == time_of(number) && sample->value == value_of(sample->series, number));
  return &list[number];
}

static bool is_waiting(const entry_t *entry) { return entry->id == 0 && !entry->lost; }

static const entry_t *first_waiting(uint32_t series) {
  for (uint32_t i = 0; i < list_size; i++) {
    if (is_waiting(&list[i]) && list[i].series == series) {
      return &list[i];
    }
  }
  return NULL;
}

/* Reads what is really on the flash, also while the chip does not answer. */
static int look_behind(uint64_t id, speiz_sample_t samples[LOOK_SIZE]) {
  bool silence_armed = ram.silence_armed;
  ram.silence_armed = false;
  int count = speiz_read(&history, id, samples, LOOK_SIZE);
  ram.silence_armed = silence_armed;
  return count;
}

/* The next sample of a series must be the first one that waits. After trouble it can come twice. */
static void find_new(void) {
  speiz_sample_t samples[LOOK_SIZE];
  int count;

  while ((count = look_behind(last_id, samples)) > 0) {
    looks_empty = false;
    for (int i = 0; i < count; i++) {
      entry_t *entry = entry_of(&samples[i]);
      uint32_t boot = restarted ? last_boot + 1 : last_boot;
      bool is_copy = had_trouble && entry->id != 0;

      assert(samples[i].id > last_id);
      assert(is_copy || entry == first_waiting(entry->series));
      assert(is_copy || samples[i].boot == boot || (had_trouble && samples[i].boot > boot));
      last_id = entry->id = samples[i].id;
      if (!is_copy) {
        last_boot = samples[i].boot;
        restarted = false;
      }
    }
  }
  assert(count == 0 || trouble);
}

/* One call can save more than fits on a small flash. So look before a block is erased. */
static int look_and_erase(void *ctx, uint32_t block) {
  if (ram.powered) {
    find_new();
  }
  return ram_erase(ctx, block);
}

/* Everything that was found once must still be there, except for the oldest blocks. */
static void check_history(void) {
  speiz_sample_t samples[LOOK_SIZE];
  uint64_t after = 0;
  uint32_t oldest_block = 0;
  int count;

  if (looks_empty) {
    return;
  }
  for (uint32_t i = 0; i < list_size; i++) {
    list[i].found = false;
  }
  while ((count = look_behind(after, samples)) > 0) {
    if (after == 0) {
      oldest_block = (uint32_t)(samples[0].id >> 32);
    }
    for (int i = 0; i < count; i++) {
      entry_t *entry = entry_of(&samples[i]);
      assert(samples[i].id > after);
      assert(samples[i].id == entry->id || (had_trouble && entry->id != 0));
      after = samples[i].id;
      if (after >= entry->id) { /* a second copy can be hidden until the first one is erased */
        entry->id = after;
        entry->found = true;
      }
    }
  }
  if (count < 0) {
    assert(trouble && after == 0); /* the log is closed until something is saved */
    return;
  }
  for (uint32_t i = 0; i < list_size; i++) {
    if (list[i].id != 0 && !list[i].found && !list[i].lost) {
      assert(list[i].id >> 32 < oldest_block || erasing_can_fail);
      list[i].lost = true;
    }
  }
}

static uint64_t distance(uint64_t one, uint64_t other) {
  return one > other ? one - other : other - one;
}

static void check_limits(uint64_t now) {
  uint32_t waiting[SERIES_COUNT] = {0};

  for (uint32_t i = 0; i < list_size; i++) {
    if (is_waiting(&list[i])) {
      uint32_t samples = ++waiting[list[i].series];
      assert(config.save_after_samples == 0 || samples < config.save_after_samples);
      assert(config.save_after_time == 0 || distance(now, time_of(i)) < config.save_after_time);
    }
  }
}

static void end_trouble(void) {
  trouble = trouble && (ram.broken_blocks != 0 || ram.read_error_armed || ram.cut_armed ||
                        ram.silence_armed || looks_empty);
}

static bool save(void) {
  bool works = speiz_save(&history) == 0;

  assert(works || trouble || !ram.powered);
  if (works) {
    find_new();
    for (uint32_t series = 0; series < SERIES_COUNT; series++) {
      assert(first_waiting(series) == NULL);
    }
    end_trouble();
  }
  return works;
}

static void restart(void) {
  bool silence_armed = ram.silence_armed && !ram.hears_in_silence;

  ram.silence_armed = false;
  speiz_flash_ram_power_on(&ram);
  if (speiz_open(&history, &config) != 0) {
    assert(trouble && speiz_save(&history) == 0);
  }
  find_new(); /* the last chunk can be complete, although the power failed before speiz knew */
  for (uint32_t i = 0; i < list_size; i++) {
    list[i].lost |= is_waiting(&list[i]);
  }
  restarted = true;
  check_history();
  if (silence_armed) { /* once more, and now the chip stops answering */
    ram.silence_armed = true;
    looks_empty = speiz_open(&history, &config) != 0 || ram.reads_until_silence == 0;
  }
  end_trouble();
}

static void add(uint8_t series) {
  uint32_t writes = ram.prog_calls;
  uint32_t number = list_size++;
  entry_t *entry = &list[number];

  *entry = (entry_t){.series = series};
  if (speiz_add(&history, series, time_of(number), value_of(series, number)) != 0) {
    assert((trouble || !ram.powered) && entry->id == 0);
    entry->lost = true;
  }
  if (ram.powered && ram.prog_calls != writes) {
    find_new();
  }
  if (ram.powered && !trouble) {
    check_limits(time_of(number));
  }
}

/* Sensors are often read together. So in every round, each of the chosen series gets a sample. */
static void add_rounds(uint32_t rounds, uint8_t chosen) {
  for (uint32_t i = 0; i < rounds * SERIES_COUNT; i++) {
    uint8_t series = (uint8_t)(i % SERIES_COUNT);
    bool is_running = ram.powered || only_chip;
    if (is_running && list_size < MAX_SAMPLES && (chosen >> series & 1) != 0) {
      add(series);
    }
  }
}

static void step(uint8_t action, uint8_t number) {
  uint32_t erases = ram.erase_calls;
  uint8_t choice = action / 16;

  switch (action % 16) {
  case 0: /* the power fails during a later step */
  case 1:
    only_chip = action % 16 == 1;
    trouble |= only_chip;
    speiz_flash_ram_tear_on_cut(&ram, choice);
    speiz_flash_ram_cut_power_after(&ram, number);
    break;
  case 2:
    trouble = true;
    if (choice < 8 || ram.broken_blocks != 0) {
      speiz_flash_ram_fail_read_after(&ram, number);
    } else {
      speiz_flash_ram_go_silent_after(&ram, number);
      ram.silent_byte = choice % 2 == 0 ? 0x00 : 0xFF;
      ram.hears_in_silence = choice < 12 && !looks_empty;
    }
    break;
  case 3:
    trouble = true;
    ram.silence_armed = false; /* one lasting fault at a time */
    speiz_flash_ram_break_blocks(&ram, number, (speiz_flash_ram_fault_t)(choice % 5));
    erasing_can_fail |= ram.fault <= SPEIZ_FLASH_RAM_ERASE_DOES_NOTHING;
    break;
  case 4:
    speiz_flash_ram_break_blocks(&ram, 0, ram.fault);
    ram.silence_armed = false;
    break;
  case 5:
    restart();
    break;
  case 6:
    save();
    break;
  default:
    add_rounds(1 + number % 32, choice);
  }
  had_trouble |= trouble;
  if (!ram.powered && !only_chip) {
    restart();
  }
  if (!ram.powered) {
    speiz_flash_ram_power_on(&ram);
  }
  find_new();
  if (ram.erase_calls != erases) {
    check_history();
  }
}

/* The first bytes are the settings, then every two bytes are one step. */
static void play(const uint8_t *story, size_t size) {
  static const struct {
    uint32_t samples;
    uint64_t time;
  } limits[] = {{1, 0}, {2, 0}, {10, 0}, {256, 0}, {0, 1}, {0, 10}, {0, UINT64_MAX}, {10, 20}};
  uint32_t memory_size = MIN_MEMORY_SIZE + story[1];

  speiz_flash_ram_init(&ram, &flash, chip, BLOCK_SIZE, 2 + story[0] / 6 % (MAX_BLOCK_COUNT - 1),
                       (uint16_t)(1u << story[0] % 6));
  ram.strict = true;
  ram_erase = flash.erase;
  flash.erase = look_and_erase;
  config = (speiz_config_t){.flash = &flash,
                            .memory = memory + sizeof memory - memory_size,
                            .memory_size = memory_size,
                            .save_after_samples = limits[story[2] % 8].samples,
                            .save_after_time = limits[story[2] % 8].time};
  list_size = last_boot = 0;
  last_id = 0;
  only_chip = trouble = had_trouble = erasing_can_fail = looks_empty = false;

  restart();
  for (size_t i = MIN_STORY_SIZE; i + 1 < size && list_size < MAX_SAMPLES; i += 2) {
    step(story[i], story[i + 1]);
  }
  /* The flash works again, so speiz must save what still waits, and one more sample. */
  speiz_flash_ram_power_on(&ram);
  speiz_flash_ram_break_blocks(&ram, 0, ram.fault);
  ram.silence_armed = false;
  add(0);
  for (uint32_t tries = 0; !save(); tries++) {
    assert(tries < MAX_SAMPLES);
  }
  check_history();
}

#endif
