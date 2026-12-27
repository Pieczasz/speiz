/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_CODEC_H
#define SPEIZ_CODEC_H

#include "speiz_chunk.h"
#include "speiz_rlgr.h"

#define SPEIZ_CODEC_MIN_CAPACITY 24u /* enough for two samples of any size */

/* Values grow forwards and times grow backwards from the end, so both fit in one buffer. */
typedef struct speiz_encoder {
  uint64_t first_time; /* belongs in the chunk header, like `samples` */
  uint64_t last_time;
  uint32_t last_step;
  uint32_t last_value;
  speiz_bit_writer_t value_bits;
  speiz_bit_writer_t time_bits;
  speiz_rlgr_t value_coder;
  speiz_rlgr_t time_coder;
  uint16_t samples;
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

void speiz_encoder_init(speiz_encoder_t *encoder, uint8_t *payload, uint16_t capacity);

/* Returns false, and changes nothing, if the sample needs a new chunk. */
bool speiz_encoder_add(speiz_encoder_t *encoder, uint64_t time, int32_t value);

/* Returns the payload size. The next sample starts a new payload in the same buffer. */
uint16_t speiz_encoder_finish(speiz_encoder_t *encoder);

/* The payload stays on flash. If it cannot be read, speiz_decoder_next says so. */
void speiz_decoder_init(speiz_decoder_t *decoder, const speiz_flash_t *flash, uint32_t block,
                        const speiz_chunk_header_t *chunk);

/* Returns 1, 0 at the end or if the payload ends too early, or -1 if the flash cannot be read. */
int speiz_decoder_next(speiz_decoder_t *decoder, uint64_t *time, int32_t *value);

#endif
