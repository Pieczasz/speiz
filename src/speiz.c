/* SPDX-License-Identifier: MIT */
#include "speiz.h"

#include "speiz_log.h"
#include "speiz_slots.h"

#include <stddef.h>

#define MAX_SERIES (SPEIZ_CHUNK_MAX_SERIES - 1u) /* the last one is reserved for speiz itself */

const char *speiz_version(void) { return SPEIZ_VERSION_STRING; }

/* Without a limit, samples could wait for days. Somebody who forgot it should notice that. */
static bool can_collect(const speiz_config_t *config) {
  return config->memory != NULL && config->memory_size >= SPEIZ_SLOTS_MIN_SIZE &&
         (config->save_after_samples != 0 || config->save_after_time != 0);
}

int speiz_open(speiz_t *speiz, const speiz_config_t *config) {
  const speiz_flash_t *flash = config->flash;

  *speiz = (speiz_t){.save_after_time = config->save_after_time,
                     .save_after_samples = config->save_after_samples};
  if (flash == NULL || !can_collect(config)) {
    return SPEIZ_ERROR_USAGE;
  }
  speiz->slots.memory = config->memory;
  speiz->slots.size = config->memory_size;
  speiz->slots.max_payload =
      flash->block_size - SPEIZ_BLOCK_HEADER_SIZE - SPEIZ_CHUNK_MAX_HEADER_SIZE;
  return speiz_log_open(&speiz->log, flash);
}

/* Returns the reason if nothing can be saved, also later. An error of the flash can go away. */
static int lasting_error(const speiz_t *speiz) {
  if (speiz->slots.size == 0) {
    return SPEIZ_ERROR_USAGE; /* never opened, or with wrong settings */
  }
  return speiz->log.error == SPEIZ_ERROR_FLASH ? 0 : speiz->log.error;
}

/* If this fails, the samples stay in memory. */
static int save(speiz_t *speiz, speiz_slot_t *slot) {
  speiz_chunk_header_t header = {.first_time = slot->encoder.first_time,
                                 .samples = slot->encoder.samples,
                                 .payload_size = (uint16_t)speiz_encoder_size(&slot->encoder),
                                 .series = slot->encoder.series};
  int result = speiz_log_append(&speiz->log, &header, slot->payload);
  if (result == 0) {
    speiz_slots_empty(&speiz->slots, slot);
  }
  return result;
}

/* In both directions, because a clock can be set back. */
static uint64_t distance(uint64_t one, uint64_t other) {
  return one > other ? one - other : other - one;
}

/* Whether a series has reached one of the limits. */
static bool is_due(const speiz_t *speiz, const speiz_encoder_t *encoder, uint64_t time) {
  uint32_t max_samples = speiz->save_after_samples;
  uint64_t max_time = speiz->save_after_time;

  return (max_samples != 0 && encoder->samples >= max_samples) ||
         (max_time != 0 && distance(time, encoder->first_time) >= max_time);
}

/* Saves the series that are due at `time`, or all of them. `slot` is only passed in so that it
 * takes space on the stack once. */
static int save_waiting(speiz_t *speiz, speiz_slot_t *slot, bool all, uint64_t time) {
  int result = 0;

  slot->payload = NULL;
  while (result == 0 && speiz_slots_next(&speiz->slots, slot)) {
    if (slot->encoder.samples > 0 && (all || is_due(speiz, &slot->encoder, time))) {
      result = save(speiz, slot);
    }
  }
  return result;
}

int speiz_add(speiz_t *speiz, uint32_t series, uint64_t time, int32_t value) {
  speiz_slot_t slot;
  int result = series > MAX_SERIES ? SPEIZ_ERROR_USAGE : lasting_error(speiz);

  while (result == 0 && !speiz_slots_add(&speiz->slots, series, time, value, &slot)) {
    result = save(speiz, &slot);
  }
  if (result == 0) { /* now the sample is taken, also if saving fails */
    (void)save_waiting(speiz, &slot, false, time);
  }
  return result;
}

int speiz_save(speiz_t *speiz) {
  speiz_slot_t slot;
  int result = lasting_error(speiz);

  if (result == 0) {
    result = save_waiting(speiz, &slot, true, 0);
  }
  if (result == 0 && speiz->log.error != 0) { /* nothing had to be saved */
    result = speiz_log_open(&speiz->log, speiz->log.flash);
  }
  return result;
}
