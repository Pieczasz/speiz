/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_CODEC_H
#define SPEIZ_CODEC_H

#include "speiz_rlgr.h"

#include <stdbool.h>

#define SPEIZ_CODEC_RLGR 1u
#define SPEIZ_CODEC_MAX_SAMPLES 256u
#define SPEIZ_CODEC_MIN_CAPACITY 24u /* two samples of any size */

/* Payload: number of samples minus 1, then the values, then the times. The times are stored
 * backwards from the last byte. This way both can grow in one buffer while samples arrive, and the
 * reader finds both without a stored length. */
typedef struct speiz_encoder {
  uint64_t first_time;
  uint64_t last_time;
  uint32_t last_step;
  uint32_t last_value;
  speiz_bit_writer_t value_bits;
  speiz_bit_writer_t time_bits;
  speiz_rlgr_t value_coder;
  speiz_rlgr_t time_coder;
  uint16_t capacity;
  uint16_t count;
} speiz_encoder_t;

typedef struct speiz_decoder {
  speiz_bit_reader_t value_bits;
  speiz_bit_reader_t time_bits;
  speiz_rlgr_t value_coder;
  speiz_rlgr_t time_coder;
  uint64_t time;
  uint32_t step;
  uint32_t value;
  uint16_t count;
  uint16_t index;
} speiz_decoder_t;

/* `capacity` is at least SPEIZ_CODEC_MIN_CAPACITY. */
void speiz_encoder_init(speiz_encoder_t *encoder, uint8_t *payload, uint16_t capacity);

/* Returns false, and changes nothing, if the sample needs a new chunk: this one is full, or the
 * clock went back or more than UINT32_MAX ahead. The first sample of a chunk is always accepted.
 * The log refuses chunks that start after SPEIZ_CHUNK_MAX_TIME. */
bool speiz_encoder_add(speiz_encoder_t *encoder, uint64_t time, int32_t value);

/* Returns the payload size, 0 if there are no samples. The next sample starts a new payload in the
 * same buffer. `first_time` stays until then. */
uint16_t speiz_encoder_finish(speiz_encoder_t *encoder);

void speiz_decoder_init(speiz_decoder_t *decoder, const uint8_t *payload, uint16_t payload_size,
                        uint64_t first_time);

/* Returns 1 if there is another sample, 0 at the end, -1 if the payload ends too early. Other
 * damage gives wrong samples, so check the CRC of the chunk first. After -1 there are no more
 * samples. */
int speiz_decoder_next(speiz_decoder_t *decoder, uint64_t *time, int32_t *value);

#endif
