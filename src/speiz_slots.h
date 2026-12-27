/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_SLOTS_H
#define SPEIZ_SLOTS_H

#include "speiz_codec.h"

/* Room for a slot with one sample. */
#define SPEIZ_SLOTS_MIN_SIZE (sizeof(speiz_encoder_t) + SPEIZ_CODEC_MAX_GROWTH)

/* Where samples wait until they are saved. All series share the memory. */
typedef struct speiz_slots {
  uint8_t *memory; /* at any address */
  uint32_t size;
  uint32_t used;
  uint32_t max_payload; /* the largest one that fits in a block */
} speiz_slots_t;

/* The samples of one series that wait to be saved. Not valid anymore when another slot changes. */
typedef struct speiz_slot {
  speiz_encoder_t encoder;
  uint8_t *payload; /* NULL to start with the first slot */
} speiz_slot_t;

/* Goes to the next slot. Returns false if there is none. */
bool speiz_slots_next(const speiz_slots_t *slots, speiz_slot_t *slot);

/* Returns false if there is no room. Then save and empty `slot`, and try again. */
bool speiz_slots_add(speiz_slots_t *slots, uint32_t series, uint64_t time, int32_t value,
                     speiz_slot_t *slot);

/* Removes the samples. The encoder stays, because it has learned how large they usually are. */
void speiz_slots_empty(speiz_slots_t *slots, speiz_slot_t *slot);

#endif
