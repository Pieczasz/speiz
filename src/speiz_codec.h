/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_CODEC_H
#define SPEIZ_CODEC_H

#include "speiz_chunk.h"
#include "speiz_rlgr.h"

#define SPEIZ_CODEC_MAX_GROWTH 16u /* bytes that one sample can add, 8 in each list */

/* What is needed to continue a payload. It does not know where the payload is, so both can be
 * moved. Start with zeros and the series. */
typedef struct speiz_encoder {
  uint64_t first_time; /* belongs in the chunk header, like `samples` and `series` */
  uint64_t last_time;
  uint32_t last_step;
  uint32_t last_value;
  speiz_rlgr_t value_coder;
  speiz_rlgr_t time_coder;
  uint16_t value_bits; /* how long the values are */
  uint16_t time_bits;
  uint16_t samples;
  uint8_t series;
} speiz_encoder_t;

typedef struct speiz_decoder {
  speiz_bit_reader_t value_bits;
  speiz_bit_reader_t time_bits;
  speiz_rlgr_t value_coder;
  speiz_rlgr_t time_coder;
  uint64_t time;
  uint32_t step;
  uint32_t value;
  uint16_t samples_left;
} speiz_decoder_t;

/* The size of the payload. */
uint32_t speiz_encoder_size(const speiz_encoder_t *encoder);

/* Whether a sample with this time can be added, and the payload stays within `max_size`. */
bool speiz_encoder_has_room(const speiz_encoder_t *encoder, uint64_t time, uint32_t max_size);

/* Adds a sample to a payload. What is behind it, up to `end`, moves back, so there must be
 * SPEIZ_CODEC_MAX_GROWTH free bytes at `end`. Returns by how much the payload has grown. */
uint32_t speiz_encoder_add(speiz_encoder_t *encoder, uint8_t *payload, const uint8_t *end,
                           uint64_t time, int32_t value);

/* The next sample starts a new payload. The levels stay, because its numbers will be similar. */
void speiz_encoder_restart(speiz_encoder_t *encoder);

/* The payload stays on flash. If it cannot be read, speiz_decoder_next says so. */
void speiz_decoder_init(speiz_decoder_t *decoder, const speiz_flash_t *flash, uint32_t block,
                        const speiz_chunk_header_t *chunk);

/* Returns 1, 0 at the end or if the payload ends too early, or an error. */
int speiz_decoder_next(speiz_decoder_t *decoder, uint64_t *time, int32_t *value);

#endif
