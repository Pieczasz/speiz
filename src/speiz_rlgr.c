/* SPDX-License-Identifier: MIT */
#include "speiz_rlgr.h"

#define LEVELS_PER_BIT 8u
#define MAX_RUN_LEVEL (15 * LEVELS_PER_BIT)
#define MAX_NUMBER_LEVEL (26 * LEVELS_PER_BIT)

/* This many ones in a row mean that all 32 bits of the number follow. */
#define ESCAPE_ONES 16u

/* Set in `zeros` while reading if a number ends the run. */
#define NUMBER_FOLLOWS 0x8000u

enum {
  RUN_START_BITS = 4,
  NUMBER_START_BITS = 5,
};

/* How much a level changes. All numbers in this file are part of the format. */
enum {
  AFTER_NO_ONES = -2,
  AFTER_ZERO = 3,
  AFTER_NOT_ZERO = -3,
  AFTER_FULL_RUN = 4,
  AFTER_BROKEN_RUN = -6,
};

static uint8_t change_level(uint8_t level, int32_t change, int32_t max) {
  int32_t changed = level + change;
  if (changed < 0) {
    return 0;
  }
  return (uint8_t)(changed > max ? max : changed);
}

static void change_run_level(speiz_rlgr_t *rlgr, int32_t change) {
  rlgr->run_level = change_level(rlgr->run_level, change, MAX_RUN_LEVEL);
}

/* One leading 1 is a good fit, none means the level is too high. */
static void adapt_number_level(speiz_rlgr_t *rlgr, uint32_t ones) {
  if (ones == 0) {
    rlgr->number_level = change_level(rlgr->number_level, AFTER_NO_ONES, MAX_NUMBER_LEVEL);
  } else if (ones > 1) {
    rlgr->number_level = change_level(rlgr->number_level, (int32_t)ones, MAX_NUMBER_LEVEL);
  }
}

static void put_number(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer, uint32_t number) {
  uint32_t low_bits = rlgr->number_level / LEVELS_PER_BIT;
  uint32_t ones = number >> low_bits;

  if (ones >= ESCAPE_ONES) {
    ones = ESCAPE_ONES;
    low_bits = 32;
  }
  speiz_put_bits(writer, UINT32_MAX, ones);
  if (ones < ESCAPE_ONES) {
    speiz_put_bits(writer, 0, 1);
  }
  speiz_put_bits(writer, number, low_bits);
  adapt_number_level(rlgr, ones);
}

static uint32_t get_number(speiz_rlgr_t *rlgr, speiz_bit_reader_t *reader) {
  uint32_t low_bits = rlgr->number_level / LEVELS_PER_BIT;
  uint32_t number;
  uint32_t ones = 0;

  while (ones < ESCAPE_ONES && speiz_get_bits(reader, 1) == 1) {
    ones++;
  }
  if (ones < ESCAPE_ONES) {
    number = (ones << low_bits) | speiz_get_bits(reader, low_bits);
  } else {
    number = speiz_get_bits(reader, 32);
  }
  adapt_number_level(rlgr, ones);
  return number;
}

void speiz_rlgr_put_levels(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer) {
  uint32_t run_start = rlgr->run_level / LEVELS_PER_BIT;
  uint32_t number_start = rlgr->number_level / LEVELS_PER_BIT;

  speiz_put_bits(writer, run_start, RUN_START_BITS);
  speiz_put_bits(writer, number_start, NUMBER_START_BITS);
  rlgr->run_level = (uint8_t)(run_start * LEVELS_PER_BIT);
  rlgr->number_level = (uint8_t)(number_start * LEVELS_PER_BIT);
}

void speiz_rlgr_put(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer, uint32_t number) {
  uint32_t run_bits = rlgr->run_level / LEVELS_PER_BIT;

  if (run_bits == 0) {
    put_number(rlgr, writer, number);
    change_run_level(rlgr, number == 0 ? AFTER_ZERO : AFTER_NOT_ZERO);
  } else if (number == 0) {
    rlgr->zeros++;
    if (rlgr->zeros == 1u << run_bits) {
      speiz_put_bits(writer, 0, 1);
      rlgr->zeros = 0;
      change_run_level(rlgr, AFTER_FULL_RUN);
    }
  } else {
    speiz_put_bits(writer, 1, 1);
    speiz_put_bits(writer, rlgr->zeros, run_bits);
    rlgr->zeros = 0;
    put_number(rlgr, writer, number - 1); /* it is not 0, so it can be stored as one less */
    change_run_level(rlgr, AFTER_BROKEN_RUN);
  }
}

/* Writes the open run as a full one. The decoder stops after the last sample anyway. */
void speiz_rlgr_finish(speiz_rlgr_t *rlgr, speiz_bit_writer_t *writer) {
  if (rlgr->zeros > 0) {
    speiz_put_bits(writer, 0, 1);
    rlgr->zeros = 0;
  }
}

void speiz_rlgr_get_levels(speiz_rlgr_t *rlgr, speiz_bit_reader_t *reader) {
  rlgr->run_level = (uint8_t)(speiz_get_bits(reader, RUN_START_BITS) * LEVELS_PER_BIT);
  rlgr->number_level = (uint8_t)(speiz_get_bits(reader, NUMBER_START_BITS) * LEVELS_PER_BIT);
  rlgr->zeros = 0;
}

uint32_t speiz_rlgr_get(speiz_rlgr_t *rlgr, speiz_bit_reader_t *reader) {
  uint32_t run_bits = rlgr->run_level / LEVELS_PER_BIT;
  uint32_t number;

  if (run_bits == 0) {
    number = get_number(rlgr, reader);
    change_run_level(rlgr, number == 0 ? AFTER_ZERO : AFTER_NOT_ZERO);
    return number;
  }
  if (rlgr->zeros == 0) {
    if (speiz_get_bits(reader, 1) == 0) {
      rlgr->zeros = (uint16_t)((1u << run_bits) - 1);
      change_run_level(rlgr, AFTER_FULL_RUN);
      return 0;
    }
    rlgr->zeros = (uint16_t)(NUMBER_FOLLOWS | speiz_get_bits(reader, run_bits));
  }
  if (rlgr->zeros != NUMBER_FOLLOWS) {
    rlgr->zeros--;
    return 0;
  }
  rlgr->zeros = 0;
  number = get_number(rlgr, reader) + 1;
  change_run_level(rlgr, AFTER_BROKEN_RUN);
  return number;
}
