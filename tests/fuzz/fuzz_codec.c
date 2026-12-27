/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"
#include "speiz_codec.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SIZE 4096u
#define MAX_SAMPLE_SIZE 9u

typedef struct sample {
  uint64_t time;
  int32_t value;
} sample_t;

static uint8_t chip[SPEIZ_BLOCK_HEADER_SIZE + MAX_SIZE];
static sample_t samples[SPEIZ_CHUNK_MAX_SAMPLES];

/* Puts the payload at the end of a block, so the flash returns an error if too much is read. */
static uint32_t decode(speiz_chunk_header_t chunk, const uint8_t *payload) {
  speiz_flash_ram_t ram;
  speiz_flash_t flash;
  speiz_decoder_t decoder;
  uint64_t time;
  int32_t value;
  uint32_t count = 0;
  int result;

  speiz_flash_ram_init(&ram, &flash, chip, sizeof chip, 1, 1);
  chunk.payload_off = (uint32_t)sizeof chip - chunk.payload_size;
  memcpy(chip + chunk.payload_off, payload, chunk.payload_size);
  speiz_decoder_init(&decoder, &flash, 0, &chunk);
  while ((result = speiz_decoder_next(&decoder, &time, &value)) == 1) {
    assert(count < chunk.samples);
    samples[count++] = (sample_t){time, value};
  }
  assert(result == 0 && speiz_decoder_next(&decoder, &time, &value) == 0);
  return count;
}

static void expect_same_after_encoding(const sample_t *expected, uint32_t count,
                                       uint32_t max_size) {
  uint8_t *payload = malloc(max_size); /* so that the sanitizer notices every byte outside */
  speiz_encoder_t encoder = {0};

  assert(payload != NULL);
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t *end = payload + speiz_encoder_size(&encoder);
    if (!speiz_encoder_has_room(&encoder, expected[i].time, max_size)) {
      break;
    }
    speiz_encoder_add(&encoder, payload, end, expected[i].time, expected[i].value);
  }
  assert(encoder.samples > 0);

  const speiz_chunk_header_t chunk = {.first_time = encoder.first_time,
                                      .samples = encoder.samples,
                                      .payload_size = (uint16_t)speiz_encoder_size(&encoder)};
  assert(decode(chunk, payload) == encoder.samples);
  for (uint32_t i = 0; i < encoder.samples; i++) {
    assert(samples[i].time == expected[i].time && samples[i].value == expected[i].value);
  }
  free(payload);
}

static void fuzz_payload(const uint8_t *data, size_t size, uint8_t samples_minus_1) {
  const speiz_chunk_header_t chunk = {.first_time = UINT64_MAX / 2,
                                      .samples = (uint16_t)(samples_minus_1 + 1),
                                      .payload_size = (uint16_t)size};
  sample_t decoded[SPEIZ_CHUNK_MAX_SAMPLES];
  uint32_t count = decode(chunk, data);

  memcpy(decoded, samples, sizeof decoded);
  if (count > 0) {
    expect_same_after_encoding(decoded, count, MAX_SIZE);
  }
}

static void fuzz_samples(const uint8_t *data, size_t size, uint8_t extra_size) {
  sample_t chosen[SPEIZ_CHUNK_MAX_SAMPLES] = {0};
  uint64_t time = 0;
  uint32_t count = 0;

  for (; size >= MAX_SAMPLE_SIZE && count < SPEIZ_CHUNK_MAX_SAMPLES; count++) {
    uint32_t step;
    memcpy(&step, data, sizeof step);
    memcpy(&chosen[count].value, data + sizeof step, sizeof chosen[count].value);
    time += (uint64_t)step >> data[8] % 32;
    chosen[count].time = time;
    data += MAX_SAMPLE_SIZE;
    size -= MAX_SAMPLE_SIZE;
  }
  if (count > 0) {
    expect_same_after_encoding(chosen, count, SPEIZ_CODEC_MAX_GROWTH + 4u * extra_size);
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < 3 || size > MAX_SIZE) {
    return -1;
  }
  if (data[0] % 2 == 0) {
    fuzz_payload(data + 2, size - 2, data[1]);
  } else {
    fuzz_samples(data + 2, size - 2, data[1]);
  }
  return 0;
}
