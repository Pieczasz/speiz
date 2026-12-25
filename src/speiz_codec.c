/* SPDX-License-Identifier: MIT */
#include "speiz_codec.h"

#include <string.h>

#define COUNT_SIZE 1u
#define LENGTH_BITS 6u

static uint32_t bytes_for(uint32_t bits) { return (bits + 7) / 8; }

/* 0, -1, 1, -2, 2 become 0, 1, 2, 3, 4, so small changes in both directions are small numbers. */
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

static void start_numbers(speiz_rlgr_t *rlgr, speiz_bit_writer_t *bits, uint32_t first) {
  uint32_t length = bit_length(first);
  speiz_put_bits(bits, length, LENGTH_BITS);
  speiz_put_bits(bits, first, length);
  speiz_rlgr_start(rlgr, bits);
}

static uint32_t open_numbers(speiz_rlgr_t *rlgr, speiz_bit_reader_t *bits) {
  uint32_t length = speiz_get_bits(bits, LENGTH_BITS);
  uint32_t first = speiz_get_bits(bits, length);
  speiz_rlgr_open(rlgr, bits);
  return first;
}

void speiz_encoder_init(speiz_encoder_t *encoder, uint8_t *payload, uint16_t capacity) {
  memset(encoder, 0, sizeof *encoder);
  encoder->value_bits =
      (speiz_bit_writer_t){.first = payload + COUNT_SIZE, .direction = SPEIZ_FORWARDS};
  encoder->time_bits =
      (speiz_bit_writer_t){.first = payload + capacity - 1, .direction = SPEIZ_BACKWARDS};
}

static uint8_t *payload_of(const speiz_encoder_t *encoder) {
  return encoder->value_bits.first - COUNT_SIZE;
}

static bool is_empty(const speiz_encoder_t *encoder) { return encoder->value_bits.bits_used == 0; }

static void start_payload(speiz_encoder_t *encoder, uint64_t time, uint32_t value) {
  payload_of(encoder)[0] = 0;
  encoder->first_time = time;
  start_numbers(&encoder->value_coder, &encoder->value_bits, zigzag(value));
}

static bool has_room(const speiz_encoder_t *encoder) {
  const uint8_t *payload = payload_of(encoder);
  uint32_t capacity = (uint32_t)(encoder->time_bits.first + 1 - payload);
  uint32_t used = COUNT_SIZE + bytes_for(encoder->value_bits.bits_used + SPEIZ_RLGR_MAX_BITS) +
                  bytes_for(encoder->time_bits.bits_used + SPEIZ_RLGR_MAX_BITS);
  return payload[0] < SPEIZ_CODEC_MAX_SAMPLES - 1 && used <= capacity;
}

static bool continues_payload(const speiz_encoder_t *encoder, uint64_t time) {
  return has_room(encoder) && time >= encoder->last_time && time - encoder->last_time <= UINT32_MAX;
}

static void add_step(speiz_encoder_t *encoder, uint32_t step) {
  if (encoder->time_bits.bits_used == 0) {
    start_numbers(&encoder->time_coder, &encoder->time_bits, step);
  } else {
    speiz_rlgr_put(&encoder->time_coder, &encoder->time_bits, zigzag(step - encoder->last_step));
  }
  encoder->last_step = step;
}

bool speiz_encoder_add(speiz_encoder_t *encoder, uint64_t time, int32_t value) {
  uint32_t new_value = (uint32_t)value;

  if (is_empty(encoder)) {
    start_payload(encoder, time, new_value);
  } else if (continues_payload(encoder, time)) {
    uint32_t change = zigzag(new_value - encoder->last_value);
    speiz_rlgr_put(&encoder->value_coder, &encoder->value_bits, change);
    add_step(encoder, (uint32_t)(time - encoder->last_time));
    payload_of(encoder)[0]++;
  } else {
    return false;
  }
  encoder->last_time = time;
  encoder->last_value = new_value;
  return true;
}

uint16_t speiz_encoder_finish(speiz_encoder_t *encoder) {
  if (is_empty(encoder)) {
    return 0;
  }
  speiz_rlgr_finish(&encoder->value_coder, &encoder->value_bits);
  speiz_rlgr_finish(&encoder->time_coder, &encoder->time_bits);

  uint8_t *payload = payload_of(encoder);
  uint32_t times_off = COUNT_SIZE + bytes_for(encoder->value_bits.bits_used);
  uint32_t times_size = bytes_for(encoder->time_bits.bits_used);
  memmove(payload + times_off, encoder->time_bits.first + 1 - times_size, times_size);
  encoder->value_bits.bits_used = 0;
  encoder->time_bits.bits_used = 0;
  return (uint16_t)(times_off + times_size);
}

void speiz_decoder_init(speiz_decoder_t *decoder, const uint8_t *payload, uint16_t payload_size,
                        uint64_t first_time) {
  memset(decoder, 0, sizeof *decoder);
  if (payload_size == 0) {
    return;
  }
  uint16_t size = (uint16_t)(payload_size - COUNT_SIZE);
  decoder->value_bits = (speiz_bit_reader_t){
      .first = payload + COUNT_SIZE, .size = size, .direction = SPEIZ_FORWARDS};
  decoder->time_bits = (speiz_bit_reader_t){
      .first = payload + payload_size - 1, .size = size, .direction = SPEIZ_BACKWARDS};
  decoder->time = first_time;
  decoder->samples_left = (uint16_t)(payload[0] + 1);
}

static uint32_t next_step(speiz_decoder_t *decoder) {
  if (decoder->time_bits.bits_used == 0) {
    return open_numbers(&decoder->time_coder, &decoder->time_bits);
  }
  return decoder->step + unzigzag(speiz_rlgr_get(&decoder->time_coder, &decoder->time_bits));
}

static bool read_too_much(const speiz_decoder_t *decoder) {
  return bytes_for(decoder->value_bits.bits_used) + bytes_for(decoder->time_bits.bits_used) >
         decoder->value_bits.size;
}

int speiz_decoder_next(speiz_decoder_t *decoder, uint64_t *time, int32_t *value) {
  if (decoder->samples_left == 0) {
    return 0;
  }
  if (decoder->value_bits.bits_used == 0) {
    decoder->value = unzigzag(open_numbers(&decoder->value_coder, &decoder->value_bits));
  } else {
    decoder->value += unzigzag(speiz_rlgr_get(&decoder->value_coder, &decoder->value_bits));
    decoder->step = next_step(decoder);
    decoder->time += decoder->step;
  }
  if (read_too_much(decoder)) {
    decoder->samples_left = 0;
    return -1;
  }
  decoder->samples_left--;
  *time = decoder->time;
  *value = (int32_t)decoder->value;
  return 1;
}
