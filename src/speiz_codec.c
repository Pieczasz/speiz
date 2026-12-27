/* SPDX-License-Identifier: MIT */
#include "speiz_codec.h"

#include <string.h>

#define LENGTH_BITS 6u

static uint32_t bytes_for(uint32_t bits) { return (bits + 7) / 8; }

/* 0, -1, 1, -2, 2 become 0, 1, 2, 3, 4. */
static uint32_t zigzag(uint32_t change) { return (change << 1) ^ (0u - (change >> 31)); }
static uint32_t unzigzag(uint32_t number) { return (number >> 1) ^ (0u - (number & 1u)); }

static uint32_t bit_length(uint32_t number) {
  uint32_t length = 0;
  while (number != 0) {
    number >>= 1;
    length++;
  }
  return length;
}

/* The first number of a list is stored in full. */
static void put(speiz_rlgr_t *rlgr, speiz_bit_writer_t *bits, uint32_t number) {
  if (bits->bits_used == 0) {
    uint32_t length = bit_length(number);
    speiz_put_bits(bits, length, LENGTH_BITS);
    speiz_put_bits(bits, number, length);
    speiz_rlgr_put_levels(rlgr, bits);
  } else {
    speiz_rlgr_put(rlgr, bits, number);
  }
}

static uint32_t get(speiz_rlgr_t *rlgr, speiz_bit_reader_t *bits) {
  if (bits->bits_used == 0) {
    uint32_t length = speiz_get_bits(bits, LENGTH_BITS);
    uint32_t number = speiz_get_bits(bits, length);
    speiz_rlgr_get_levels(rlgr, bits);
    return number;
  }
  return speiz_rlgr_get(rlgr, bits);
}

uint32_t speiz_encoder_size(const speiz_encoder_t *encoder) {
  return bytes_for(encoder->value_bits) + bytes_for(encoder->time_bits);
}

bool speiz_encoder_has_room(const speiz_encoder_t *encoder, uint64_t time, uint32_t max_size) {
  return encoder->samples == 0 ||
         (encoder->samples < SPEIZ_CHUNK_MAX_SAMPLES &&
          time - encoder->last_time <= UINT32_MAX && /* a clock that was set back gives more */
          speiz_encoder_size(encoder) + SPEIZ_CODEC_MAX_GROWTH <= max_size);
}

/* Values grow forwards, and times grow backwards from the end, so both can grow in one gap. */
uint32_t speiz_encoder_add(speiz_encoder_t *encoder, uint8_t *payload, const uint8_t *end,
                           uint64_t time, int32_t value) {
  uint32_t old_size = speiz_encoder_size(encoder);
  uint8_t *first_step = payload + old_size + SPEIZ_CODEC_MAX_GROWTH - 1;
  uint8_t *gap = payload + bytes_for(encoder->value_bits);
  speiz_bit_writer_t values = {payload, encoder->value_bits, SPEIZ_FORWARDS};
  speiz_bit_writer_t times = {first_step, encoder->time_bits, SPEIZ_BACKWARDS};
  uint32_t new_value = (uint32_t)value;

  /* Open the gap. */
  memmove(gap + SPEIZ_CODEC_MAX_GROWTH, gap, (size_t)(end - gap));

  if (encoder->samples == 0) {
    encoder->first_time = time;
    encoder->last_value = 0;
  } else {
    uint32_t step = (uint32_t)(time - encoder->last_time);
    bool is_first = encoder->samples == 1;
    put(&encoder->time_coder, &times, is_first ? step : zigzag(step - encoder->last_step));
    encoder->last_step = step;
  }
  put(&encoder->value_coder, &values, zigzag(new_value - encoder->last_value));
  encoder->last_time = time;
  encoder->last_value = new_value;
  encoder->value_bits = values.bits_used;
  encoder->time_bits = times.bits_used;
  encoder->samples++;

  /* Close what is left of it. */
  uint32_t growth = speiz_encoder_size(encoder) - old_size;
  gap = payload + bytes_for(encoder->value_bits);
  memmove(gap, gap + SPEIZ_CODEC_MAX_GROWTH - growth, (size_t)(end + growth - gap));
  return growth;
}

void speiz_encoder_restart(speiz_encoder_t *encoder) {
  encoder->samples = 0;
  encoder->value_bits = 0;
  encoder->time_bits = 0;
  encoder->value_coder.zeros = 0;
  encoder->time_coder.zeros = 0;
}

void speiz_decoder_init(speiz_decoder_t *decoder, const speiz_flash_t *flash, uint32_t block,
                        const speiz_chunk_header_t *chunk) {
  speiz_bit_reader_t *values = &decoder->value_bits;
  speiz_bit_reader_t *times = &decoder->time_bits;

  memset(decoder, 0, sizeof *decoder);
  decoder->samples_left = chunk->samples;
  decoder->time = chunk->first_time;

  values->flash = flash;
  values->block = block;
  values->first = chunk->payload_off;
  values->size = chunk->payload_size;
  values->direction = SPEIZ_FORWARDS;
  *times = *values;
  times->first = chunk->payload_off + chunk->payload_size - 1; /* the last byte */
  times->direction = SPEIZ_BACKWARDS;
}

static uint32_t next_step(speiz_decoder_t *decoder) {
  bool is_first = decoder->time_bits.bits_used == 0;
  uint32_t number = get(&decoder->time_coder, &decoder->time_bits);
  return is_first ? number : decoder->step + unzigzag(number);
}

static bool read_too_much(const speiz_decoder_t *decoder) {
  return bytes_for(decoder->value_bits.bits_used) + bytes_for(decoder->time_bits.bits_used) >
         decoder->value_bits.size;
}

int speiz_decoder_next(speiz_decoder_t *decoder, uint64_t *time, int32_t *value) {
  if (decoder->samples_left == 0) {
    return 0;
  }
  bool is_first = decoder->value_bits.bits_used == 0;
  decoder->samples_left--;
  decoder->value += unzigzag(get(&decoder->value_coder, &decoder->value_bits));
  if (!is_first) {
    decoder->step = next_step(decoder);
    decoder->time += decoder->step;
  }
  if (decoder->value_bits.has_failed || decoder->time_bits.has_failed) {
    return SPEIZ_ERROR_FLASH;
  }
  if (read_too_much(decoder)) {
    decoder->samples_left = 0;
    return 0;
  }
  *time = decoder->time;
  *value = (int32_t)decoder->value;
  return 1;
}
