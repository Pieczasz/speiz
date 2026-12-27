/* SPDX-License-Identifier: MIT */
#include "speiz_slots.h"

#include <string.h>

/* Every series has a slot that is only as long as its samples need:
 *
 *   | encoder | payload | encoder | payload | ... | free |
 *   |<-- first slot --->|<-- second slot -->|     ^ used
 *
 * An encoder can be at an odd address, where many processors cannot use it. So a speiz_slot_t holds
 * a copy of it. */

static uint8_t *end_of(const speiz_slots_t *slots) { return slots->memory + slots->used; }

static bool has_free(const speiz_slots_t *slots, uint32_t size) {
  return slots->size - slots->used >= size;
}

static void store_encoder(const speiz_slot_t *slot) {
  memcpy(slot->payload - sizeof slot->encoder, &slot->encoder, sizeof slot->encoder);
}

bool speiz_slots_next(const speiz_slots_t *slots, speiz_slot_t *slot) {
  uint8_t *next = slots->memory;

  if (slot->payload != NULL) {
    next = slot->payload + speiz_encoder_size(&slot->encoder);
  }
  if (next == end_of(slots)) {
    return false;
  }
  memcpy(&slot->encoder, next, sizeof slot->encoder);
  slot->payload = next + sizeof slot->encoder;
  return true;
}

static bool find_series(const speiz_slots_t *slots, uint32_t series, speiz_slot_t *slot) {
  slot->payload = NULL;
  while (speiz_slots_next(slots, slot)) {
    if (slot->encoder.series == series) {
      return true;
    }
  }
  return false;
}

/* Returns false if all slots are empty. */
static bool find_fullest(const speiz_slots_t *slots, speiz_slot_t *fullest) {
  speiz_slot_t slot;
  uint32_t most = 0;

  slot.payload = NULL;
  while (speiz_slots_next(slots, &slot)) {
    uint32_t size = speiz_encoder_size(&slot.encoder);
    if (size > most) {
      most = size;
      *fullest = slot;
    }
  }
  return most > 0;
}

bool speiz_slots_add(speiz_slots_t *slots, uint32_t series, uint64_t time, int32_t value,
                     speiz_slot_t *slot) {
  if (find_series(slots, series, slot)) {
    if (!speiz_encoder_has_room(&slot->encoder, time, slots->max_payload)) {
      return false;
    }
    if (!has_free(slots, SPEIZ_CODEC_MAX_GROWTH)) {
      (void)find_fullest(slots, slot); /* there is one, because empty slots leave enough room */
      return false;
    }
  } else {
    if (!has_free(slots, SPEIZ_SLOTS_MIN_SIZE)) {
      if (find_fullest(slots, slot)) {
        return false;
      }
      slots->used = 0; /* all slots are empty, so other series can have the memory */
    }
    slot->encoder = (speiz_encoder_t){.series = (uint8_t)series};
    slot->payload = end_of(slots) + sizeof slot->encoder;
    slots->used += (uint32_t)sizeof slot->encoder;
  }
  slots->used += speiz_encoder_add(&slot->encoder, slot->payload, end_of(slots), time, value);
  store_encoder(slot);
  return true;
}

void speiz_slots_empty(speiz_slots_t *slots, speiz_slot_t *slot) {
  uint8_t *behind = slot->payload + speiz_encoder_size(&slot->encoder);
  size_t size = (size_t)(end_of(slots) - behind);

  speiz_encoder_restart(&slot->encoder);
  store_encoder(slot);
  memmove(slot->payload, behind, size);
  slots->used -= (uint32_t)(behind - slot->payload);
}
