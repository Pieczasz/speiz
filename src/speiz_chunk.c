/* SPDX-License-Identifier: MIT */
#include "speiz_chunk.h"

#include "speiz_bytes.h"
#include "speiz_crc32c.h"
#include "speiz_flash.h"

#define SECOND_TRY_BIT 0x80u
#define MAX_PAYLOAD_SIZE_BYTES 2u
#define MAX_TIME_BYTES 10u
#define ERASED_PAYLOAD_SIZE 0x3FFFu

enum {
  OFFSET_CRC = 0,
  OFFSET_SERIES = 4,
  OFFSET_RESTARTS = 5,     /* and SECOND_TRY_BIT */
  OFFSET_PAYLOAD_SIZE = 6, /* a varint, and the time since the block was started is the next one */
};

/* The clock can be set back while a block is in use, so small numbers in both directions stay
 * small: 0, -1, 1, -2, 2 become 0, 1, 2, 3, 4. */
static uint64_t zigzag(uint64_t change) { return (change << 1) ^ (0u - (change >> 63)); }
static uint64_t unzigzag(uint64_t number) { return (number >> 1) ^ (0u - (number & 1u)); }

uint32_t speiz_chunk_size_on_flash(const speiz_flash_t *flash, uint32_t size) {
  uint32_t low_bits = flash->prog_size - 1u;
  return (size + low_bits) & ~low_bits;
}

bool speiz_chunk_fits(const speiz_flash_t *flash, uint32_t header_size, uint32_t payload_size,
                      uint32_t space) {
  return payload_size != 0 && payload_size < ERASED_PAYLOAD_SIZE &&
         speiz_chunk_size_on_flash(flash, header_size + payload_size) <= space;
}

/* The checksum of the block header goes in too, so a chunk only counts in the block that it was
 * written for. An erase that fails can leave old chunks behind. */
static uint32_t finish_crc(uint32_t payload_crc, const speiz_block_header_t *block_header,
                           const uint8_t *first, const uint8_t *end) {
  return speiz_crc32c(payload_crc ^ block_header->crc, first, (size_t)(end - first));
}

uint8_t *speiz_chunk_seal(uint8_t *chunk, const speiz_chunk_header_t *header,
                          const speiz_block_header_t *block_header) {
  uint8_t *payload = chunk + SPEIZ_CHUNK_MAX_HEADER_SIZE;
  uint32_t payload_crc = speiz_crc32c(0, payload, header->payload_size);

  uint8_t *start =
      put_varint_before(payload, zigzag(header->first_time - block_header->first_time));
  start = put_varint_before(start, header->payload_size);
  *--start = (uint8_t)(header->restarts | (header->second_try ? SECOND_TRY_BIT : 0));
  *--start = header->series;
  uint32_t crc = finish_crc(payload_crc, block_header, start, payload);
  start -= sizeof crc;
  put_le32(start, crc);
  return start;
}

static int read_payload_crc(const speiz_flash_t *flash, uint32_t block,
                            speiz_chunk_header_t *header) {
  uint8_t part[SPEIZ_FLASH_PART_SIZE];
  uint32_t off = header->payload_off;
  uint32_t end = off + header->payload_size;
  int size;

  header->payload_crc = 0;
  while ((size = speiz_flash_read_part(flash, block, off, end, part)) > 0) {
    header->payload_crc = speiz_crc32c(header->payload_crc, part, (uint32_t)size);
    off += (uint32_t)size;
  }
  return size;
}

/* Returns 1 if there is a valid chunk right at `place`, 0 if not, -1 if it cannot be read. */
static int check(const speiz_flash_t *flash, const speiz_place_t *place,
                 speiz_chunk_header_t *header) {
  uint8_t bytes[SPEIZ_FLASH_PART_SIZE] = {0};

  int size = speiz_flash_read_part(flash, place->block, place->off, flash->block_size, bytes);
  if (size <= 0) {
    return size;
  }

  uint64_t payload_size;
  uint64_t time;
  const uint8_t *end = bytes + OFFSET_PAYLOAD_SIZE;
  end = get_varint(end, MAX_PAYLOAD_SIZE_BYTES, &payload_size);
  end = get_varint(end, MAX_TIME_BYTES, &time);

  header->series = bytes[OFFSET_SERIES];
  header->restarts = bytes[OFFSET_RESTARTS] & SPEIZ_CHUNK_MAX_RESTARTS;
  header->second_try = (bytes[OFFSET_RESTARTS] & SECOND_TRY_BIT) != 0;
  header->payload_size = (uint16_t)payload_size;
  header->first_time = place->block_header.first_time + unzigzag(time);
  header->payload_off = place->off + (uint32_t)(end - bytes);

  /* A CRC alone accepts some erased and zeroed flash, so the size has to make sense first. */
  if (!speiz_chunk_fits(flash, header->payload_off, header->payload_size, flash->block_size)) {
    return 0;
  }
  if (read_payload_crc(flash, place->block, header) != 0) {
    return -1;
  }
  uint32_t crc = finish_crc(header->payload_crc, &place->block_header, bytes + OFFSET_SERIES, end);
  return crc == get_le32(bytes + OFFSET_CRC);
}

int speiz_chunk_find(const speiz_flash_t *flash, speiz_place_t *place,
                     speiz_chunk_header_t *header) {
  uint32_t end = 0;

  for (;;) {
    int found = check(flash, place, header);
    if (found == 1) {
      place->off = speiz_chunk_size_on_flash(flash, header->payload_off + header->payload_size);
    }
    if (found != 0) {
      return found;
    }

    if (end == 0 && speiz_flash_find_end(flash, place->block, place->off, &end) != 0) {
      return -1;
    }
    if (place->off >= end) {
      return 0;
    }
    place->off += flash->prog_size;
  }
}
