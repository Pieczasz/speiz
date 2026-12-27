/* SPDX-License-Identifier: MIT */
#include "speiz_chunk.h"

#include "speiz_bytes.h"
#include "speiz_crc32c.h"

#define PART_SIZE 20u  /* bytes per read, enough for the largest chunk header */
#define WRITE_SIZE 32u /* bytes per write, and no write crosses a multiple of it */
#define CRC_SIZE 4u
#define RESTARTS_FOLLOW 0x80u      /* in the series byte: the next field exists */
#define RESTARTS_VARINT_MAX 2u     /* bytes */
#define PAYLOAD_SIZE_VARINT_MAX 2u /* bytes */
#define TIME_VARINT_MAX 10u        /* bytes */

/* 256 samples never need more. Damaged bytes often seem to be a header with a larger payload, and
 * then its checksum does not have to be calculated. FF FF read as a varint is 16383. */
#define MAX_PAYLOAD_SIZE 4096u

/* 0, -1, 1, -2, 2 become 0, 1, 2, 3, 4. A chunk can be older than the start time of its block. */
static uint64_t zigzag(uint64_t change) { return (change << 1) ^ (0u - (change >> 63)); }
static uint64_t unzigzag(uint64_t number) { return (number >> 1) ^ (0u - (number & 1u)); }

/* Rounds up to whole program units. */
static uint32_t size_on_flash(const speiz_flash_t *flash, uint32_t size) {
  uint32_t low_bits = flash->prog_size - 1u;
  return (size + low_bits) & ~low_bits;
}

static bool fits(const speiz_flash_t *flash, uint32_t payload_off, uint32_t payload_size) {
  return payload_size != 0 && payload_size <= MAX_PAYLOAD_SIZE &&
         payload_off + payload_size <= flash->block_size;
}

/* Writes everything between the checksum and the payload, from the end to the start. */
static uint8_t *put_fields(uint8_t *end, const speiz_chunk_header_t *header,
                           const speiz_block_header_t *block_header) {
  uint32_t series = header->series;
  uint32_t restarts = header->boot_id - block_header->boot_id;
  uint32_t restarts_and_try = restarts << 1 | header->second_try;

  uint8_t *start =
      speiz_put_varint_before(end, zigzag(header->first_time - block_header->first_time));
  start = speiz_put_varint_before(start, header->payload_size);
  *--start = (uint8_t)(header->samples - 1u);
  if (restarts_and_try != 0) {
    start = speiz_put_varint_before(start, restarts_and_try);
    series |= RESTARTS_FOLLOW;
  }
  *--start = (uint8_t)series;
  return start;
}

/* Returns the end. */
static const uint8_t *get_fields(const uint8_t *start, speiz_chunk_header_t *header,
                                 const speiz_block_header_t *block_header) {
  uint32_t series = *start++;
  uint64_t number = 0;

  header->series = (uint8_t)(series & ~RESTARTS_FOLLOW);
  if (series >= RESTARTS_FOLLOW) {
    start = speiz_get_varint(start, RESTARTS_VARINT_MAX, &number);
  }
  header->boot_id = block_header->boot_id + (uint32_t)(number >> 1);
  header->second_try = (number & 1u) != 0;
  header->samples = (uint16_t)(*start++ + 1u);
  start = speiz_get_varint(start, PAYLOAD_SIZE_VARINT_MAX, &number);
  header->payload_size = (uint16_t)number;
  start = speiz_get_varint(start, TIME_VARINT_MAX, &number);
  header->first_time = block_header->first_time + unzigzag(number);
  return start;
}

/* Includes the checksum of the block, so chunks left behind by a failed erase do not count. */
static uint32_t checksum(uint32_t payload_crc, const speiz_block_header_t *block_header,
                         const uint8_t *fields, const uint8_t *end) {
  return speiz_crc32c(payload_crc ^ block_header->crc, fields, (size_t)(end - fields));
}

/* Writes the header, the payload and FF up to the next program unit, as if they were one buffer. */
static void write_parts(const speiz_flash_t *flash, uint32_t block, const uint8_t *next,
                        const speiz_chunk_header_t *header, const uint8_t *payload) {
  uint64_t aligned[WRITE_SIZE / 8]; /* see the comment at `prog` in speiz.h */
  uint8_t *part = (uint8_t *)aligned;
  uint32_t off = header->off;
  uint32_t payload_end = header->payload_off + header->payload_size;
  uint32_t end = size_on_flash(flash, payload_end);

  while (off < end) {
    uint32_t used = 0;
    do {
      if (off == header->payload_off) {
        next = payload;
      }
      part[used] = off < payload_end ? *next++ : ERASED_BYTE;
      used++;
      off++;
    } while (off < end && off % WRITE_SIZE != 0);
    (void)flash->prog(flash->ctx, block, off - used, part, used);
  }
}

bool speiz_chunk_write(const speiz_flash_t *flash, const speiz_place_t *place, uint32_t off,
                       speiz_chunk_header_t *header, const uint8_t *payload) {
  uint8_t bytes[SPEIZ_CHUNK_MAX_HEADER_SIZE];
  uint8_t *end = bytes + sizeof bytes;

  if (header->boot_id - place->block_header.boot_id > SPEIZ_CHUNK_MAX_RESTARTS) {
    return false;
  }
  uint8_t *fields = put_fields(end, header, &place->block_header);
  uint8_t *start = fields - CRC_SIZE;

  header->off = off;
  header->payload_off = off + (uint32_t)(end - start);
  if (size_on_flash(flash, header->payload_off + header->payload_size) > flash->block_size) {
    return false;
  }
  header->payload_crc = speiz_crc32c(0, payload, header->payload_size);
  put_le32(start, checksum(header->payload_crc, &place->block_header, fields, end));
  write_parts(flash, place->block, start, header, payload);
  return true;
}

/* Returns how many bytes were read, 0 if nothing is left before `end`, or an error. */
static int read_part(const speiz_flash_t *flash, uint32_t block, uint32_t off, uint32_t end,
                     uint8_t part[PART_SIZE]) {
  uint32_t size = end - off;

  if (size > PART_SIZE) {
    size = PART_SIZE;
  }
  if (size > 0 && flash->read(flash->ctx, block, off, part, size) != 0) {
    return SPEIZ_ERROR_FLASH;
  }
  return (int)size;
}

/* Returns 0 or an error. */
static int read_payload_crc(const speiz_flash_t *flash, uint32_t block,
                            speiz_chunk_header_t *header) {
  uint8_t part[PART_SIZE];
  uint32_t off = header->payload_off;
  uint32_t end = off + header->payload_size;
  int size;

  header->payload_crc = 0;
  while ((size = read_part(flash, block, off, end, part)) > 0) {
    header->payload_crc = speiz_crc32c(header->payload_crc, part, (uint32_t)size);
    off += (uint32_t)size;
  }
  return size;
}

/* Moves `place` behind the chunk that starts there. Returns 1, 0 if it is invalid, or an error. */
static int read_chunk(const speiz_flash_t *flash, speiz_place_t *place,
                      speiz_chunk_header_t *header) {
  uint8_t bytes[PART_SIZE] = {0}; /* stays 0 behind the end of the block */
  const uint8_t *fields = bytes + CRC_SIZE;

  int size = read_part(flash, place->block, place->off, flash->block_size, bytes);
  if (size < 0) {
    return size;
  }
  const uint8_t *end = get_fields(fields, header, &place->block_header);
  header->off = place->off;
  header->payload_off = place->off + (uint32_t)(end - bytes);

  /* The checksum alone would accept some erased or zeroed flash. */
  if (!fits(flash, header->payload_off, header->payload_size)) {
    return 0;
  }
  int result = read_payload_crc(flash, place->block, header);
  if (result != 0) {
    return result;
  }
  if (checksum(header->payload_crc, &place->block_header, fields, end) != GET_LE32(bytes)) {
    return 0;
  }
  place->off = size_on_flash(flash, header->payload_off + header->payload_size);
  return 1;
}

/* `end` is set behind the last byte that is not erased. Returns 0 or an error. */
static int find_end(const speiz_flash_t *flash, uint32_t block, uint32_t off, uint32_t *end) {
  uint8_t part[PART_SIZE];
  int size;

  *end = off;
  while ((size = read_part(flash, block, off, flash->block_size, part)) > 0) {
    for (int i = 0; i < size; i++) {
      off++;
      if (part[i] != ERASED_BYTE) {
        *end = off;
      }
    }
  }
  return size;
}

int speiz_chunk_find(const speiz_flash_t *flash, speiz_place_t *place,
                     speiz_chunk_header_t *header) {
  uint32_t end = 0; /* only looked up if something is not valid */
  int found;

  while ((found = read_chunk(flash, place, header)) == 0) {
    if (end == 0) {
      found = find_end(flash, place->block, place->off, &end);
    }
    if (found < 0 || place->off >= end) {
      return found;
    }
    place->off += flash->prog_size;
  }
  return found;
}
