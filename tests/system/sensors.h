/* SPDX-License-Identifier: MIT */
/* What the device and the PC both know. */
#ifndef SENSORS_H
#define SENSORS_H

#include <stdint.h>

#define BLOCK_SIZE 4096u
#define BLOCK_COUNT 4u
#define PROG_SIZE 4u
#define SAVE_AFTER_SECONDS 15u
#define RUN_SECONDS 1000000u /* every start begins at a multiple of this */

enum { TEMPERATURE, VOLTAGE, SENSOR_COUNT };

/* The values follow from the time, so the PC can check every sample. */
static int32_t value_at(uint32_t sensor, uint64_t time) {
  uint32_t second = (uint32_t)time;
  uint32_t noise = second * 0x9E3779B9u >> 28;
  uint32_t value = sensor == TEMPERATURE ? 2000 + second / 60 % 240 : 3700 - second / 100 % 900;
  return (int32_t)(value + noise);
}

#endif
