/* SPDX-License-Identifier: MIT */
/* Starts the simulated device and pulls its plug, 50 times. Every time, the PC checks all samples
 * on the flash of the device. The arguments are the command that starts the device. */
#define _POSIX_C_SOURCE 200809L
#include "sensors.h"
#include "speiz.h"

#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define POWER_CUTS 50u

static uint8_t chip[BLOCK_COUNT][BLOCK_SIZE];
static uint64_t now; /* the clock of the device when the power failed */
static speiz_sample_t last[SENSOR_COUNT];

static int chip_read(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  (void)ctx;
  memcpy(buf, &chip[block][off], len);
  return 0;
}

static void write_file(const char *name, const void *buf, size_t size) {
  FILE *file = fopen(name, "wb");
  assert(file != NULL && fwrite(buf, 1, size, file) == size && fclose(file) == 0);
}

static void read_file(const char *name, void *buf, size_t size) {
  FILE *file = fopen(name, "rb");
  assert(file != NULL && fread(buf, 1, size, file) == size && fclose(file) == 0);
}

static void run_device(char **command, long milliseconds) {
  const struct timespec time = {.tv_nsec = milliseconds * 1000000};
  int status;
  pid_t device = fork();

  if (device == 0) {
    (void)execvp(command[0], command);
    _exit(1);
  }
  assert(device > 0 && nanosleep(&time, NULL) == 0);
  assert(kill(device, SIGKILL) == 0 && waitpid(device, &status, 0) == device);
  assert(WIFSIGNALED(status)); /* else it has stopped before */
}

/* Nothing is missing between two samples of a sensor, unless the device was off in between. */
static void check_next(const speiz_sample_t *before, const speiz_sample_t *sample) {
  if (sample->time / RUN_SECONDS == before->time / RUN_SECONDS) {
    assert(sample->time == before->time + 1 && sample->boot == before->boot);
  } else {
    assert(sample->time % RUN_SECONDS == 0 && sample->boot > before->boot);
  }
}

static void check_flash(const speiz_t *history) {
  speiz_sample_t samples[64];
  uint64_t last_id = 0;
  int count;

  memset(last, 0, sizeof last);
  while ((count = speiz_read(history, last_id, samples, 64)) > 0) {
    for (int i = 0; i < count; i++) {
      assert(samples[i].series < SENSOR_COUNT);
      speiz_sample_t *before = &last[samples[i].series];
      assert(samples[i].value == value_at(samples[i].series, samples[i].time));
      if (before->id != 0) {
        check_next(before, &samples[i]);
      }
      *before = samples[i];
    }
    last_id = samples[count - 1].id;
  }
  assert(count == 0);
}

/* How many samples of a sensor are missing at the end. */
static uint32_t lost_samples(uint32_t sensor) {
  uint64_t start = now - now % RUN_SECONDS;
  uint64_t next = last[sensor].time < start ? start : last[sensor].time + 1;
  return (uint32_t)(now + 1 - next);
}

int main(int argc, char **argv) {
  const speiz_flash_t flash = {.block_size = BLOCK_SIZE,
                               .block_count = BLOCK_COUNT,
                               .prog_size = PROG_SIZE,
                               .read = chip_read};
  const speiz_config_t config = {.flash = &flash};
  static speiz_t history;
  uint32_t most_lost = 0;

  assert(argc > 1);
  memset(chip, 0xFF, sizeof chip);
  write_file("flash.bin", chip, sizeof chip);
  write_file("clock.bin", &now, sizeof now);

  for (uint32_t i = 0; i < POWER_CUTS; i++) {
    run_device(argv + 1, 100 + i % 5 * 100);
    read_file("flash.bin", chip, sizeof chip);
    read_file("clock.bin", &now, sizeof now);
    assert(speiz_open(&history, &config) == 0);
    check_flash(&history);
    for (uint32_t sensor = 0; sensor < SENSOR_COUNT; sensor++) {
      uint32_t lost = lost_samples(sensor);
      assert(lost <= SAVE_AFTER_SECONDS + 1); /* those that waited, and the one that came last */
      most_lost = lost > most_lost ? lost : most_lost;
    }
  }
  uint32_t blocks = (uint32_t)(last[TEMPERATURE].id >> 32);
  assert(blocks > BLOCK_COUNT); /* else nothing was erased, and the device was too slow */
  printf("%u power cuts while %u blocks were written: at most %u samples of a sensor lost\n",
         POWER_CUTS, (unsigned)blocks, (unsigned)most_lost);
  return 0;
}
