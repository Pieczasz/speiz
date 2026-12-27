/* SPDX-License-Identifier: MIT */
/* The program of a device with two sensors. Its flash chip is a file on the PC, and so is its
 * clock, because both survive when the power fails. */
#include "sensors.h"
#include "speiz.h"

#include <stdio.h>
#include <string.h>

static FILE *chip_file;
static FILE *clock_file;

static int chip_read(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  (void)ctx;
  (void)fseek(chip_file, (long)(block * BLOCK_SIZE + off), SEEK_SET);
  return fread(buf, 1, len, chip_file) == len ? 0 : -1;
}

static int chip_write(uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  (void)fseek(chip_file, (long)(block * BLOCK_SIZE + off), SEEK_SET);
  return fwrite(buf, 1, len, chip_file) == len ? 0 : -1;
}

/* In small steps, so that the power can also fail in the middle. */
static int chip_prog(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  const uint8_t *bytes = buf;
  uint8_t unit[PROG_SIZE];
  int result = 0;

  for (uint32_t i = 0; i < len && result == 0; i += PROG_SIZE) {
    result = chip_read(ctx, block, off + i, unit, PROG_SIZE);
    for (uint32_t k = 0; k < PROG_SIZE; k++) {
      unit[k] &= bytes[i + k]; /* flash can only turn a 1 into a 0 */
    }
    if (result == 0) {
      result = chip_write(block, off + i, unit, PROG_SIZE);
    }
  }
  return result;
}

static int chip_erase(void *ctx, uint32_t block) {
  uint8_t erased[64];
  int result = 0;

  (void)ctx;
  memset(erased, 0xFF, sizeof erased);
  for (uint32_t off = 0; off < BLOCK_SIZE && result == 0; off += sizeof erased) {
    result = chip_write(block, off, erased, sizeof erased);
  }
  return result;
}

static uint64_t read_clock(void) {
  uint64_t now = 0;
  (void)fread(&now, 1, sizeof now, clock_file);
  return now;
}

static void write_clock(uint64_t now) {
  (void)fseek(clock_file, 0, SEEK_SET);
  (void)fwrite(&now, 1, sizeof now, clock_file);
}

static FILE *open_file(const char *name) {
  FILE *file = fopen(name, "r+b");
  (void)setvbuf(file, NULL, _IONBF, 0);
  return file;
}

int main(void) {
  static const speiz_flash_t flash = {.block_size = BLOCK_SIZE,
                                      .block_count = BLOCK_COUNT,
                                      .prog_size = PROG_SIZE,
                                      .read = chip_read,
                                      .prog = chip_prog,
                                      .erase = chip_erase};
  static uint8_t memory[300];
  static const speiz_config_t config = {.flash = &flash,
                                        .memory = memory,
                                        .memory_size = sizeof memory,
                                        .save_after_time = SAVE_AFTER_SECONDS};
  static speiz_t history;

  chip_file = open_file("flash.bin");
  clock_file = open_file("clock.bin");
  uint64_t now = (read_clock() / RUN_SECONDS + 1) * RUN_SECONDS;

  int result = speiz_open(&history, &config);
  for (; result == 0; now++) { /* until somebody pulls the plug */
    write_clock(now);
    for (uint32_t sensor = 0; sensor < SENSOR_COUNT && result == 0; sensor++) {
      result = speiz_add(&history, sensor, now, value_at(sensor, now));
    }
  }
  printf("the device has stopped with error %d\n", result);
  return 1;
}
