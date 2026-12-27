/* SPDX-License-Identifier: MIT */
#include "speiz.h"

#include <assert.h>
#include <string.h>

enum Series { TEMPERATURE, HUMIDITY, SERIES_COUNT };

static const uint32_t BLOCK_SIZE = 256;
static const uint32_t BLOCK_COUNT = 4;
static const uint32_t MINUTES = 60;

struct Chip {
  uint8_t mem[BLOCK_COUNT][BLOCK_SIZE];
};

static int chip_read(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  memcpy(buf, &static_cast<Chip *>(ctx)->mem[block][off], len);
  return 0;
}

static int chip_prog(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  memcpy(&static_cast<Chip *>(ctx)->mem[block][off], buf, len);
  return 0;
}

static int32_t value_at(uint32_t series, uint32_t minute) {
  return series == TEMPERATURE ? 2150 + static_cast<int32_t>(minute % 7) : 40;
}

/* Both series are complete and in order. */
static void check_saved(const speiz_t *history) {
  uint32_t minutes[SERIES_COUNT] = {};
  speiz_sample_t samples[32];
  uint64_t last_id = 0;
  int count;

  while ((count = speiz_read(history, last_id, samples, 32)) > 0) {
    for (int i = 0; i < count; i++) {
      uint32_t minute = minutes[samples[i].series]++;
      assert(samples[i].time == minute * 60);
      assert(samples[i].value == value_at(samples[i].series, minute));
    }
    last_id = samples[count - 1].id;
  }
  assert(count == 0 && minutes[TEMPERATURE] == MINUTES && minutes[HUMIDITY] == MINUTES);
}

int main() {
  Chip chip = {};
  speiz_flash_t flash = {};
  flash.ctx = &chip;
  flash.block_size = BLOCK_SIZE;
  flash.block_count = BLOCK_COUNT;
  flash.prog_size = 1;
  flash.read = chip_read;
  flash.prog = chip_prog;
  flash.erase = [](void *ctx, uint32_t block) { /* a lambda works too */
                                                memset(static_cast<Chip *>(ctx)->mem[block], 0xFF,
                                                       BLOCK_SIZE);
                                                return 0;
  };

  uint8_t memory[300];
  speiz_config_t config = {};
  config.flash = &flash;
  config.memory = memory;
  config.memory_size = sizeof memory;
  config.save_after_time = 900;

  speiz_t history;
  assert(speiz_open(&history, &config) == 0);
  for (uint32_t minute = 0; minute < MINUTES; minute++) {
    assert(speiz_add(&history, TEMPERATURE, minute * 60, value_at(TEMPERATURE, minute)) == 0);
    assert(speiz_add(&history, HUMIDITY, minute * 60, value_at(HUMIDITY, minute)) == 0);
  }
  assert(speiz_save(&history) == 0);
  check_saved(&history);

  speiz_t after_restart;
  assert(speiz_open(&after_restart, &config) == 0);
  check_saved(&after_restart);
  assert(strcmp(speiz_version(), SPEIZ_VERSION_STRING) == 0);
}
