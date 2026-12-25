/* SPDX-License-Identifier: MIT */
#include "speiz_chunk.h"

#include "speiz_bytes.h"
#include "speiz_crc32c.h"

#define CHECK_BUFFER_SIZE 32u
#define SECOND_TRY_BIT 0x80u

enum {
  OFFSET_SERIES = 0,
  OFFSET_CODEC = 1,
  OFFSET_PAYLOAD_SIZE = 2,
  OFFSET_FIRST_TIME = 4, /* 7 bytes */
  OFFSET_RESTARTS = 11,  /* and SECOND_TRY_BIT */
  OFFSET_CRC = 12,
};

void speiz_chunk_seal(uint8_t *chunk, const speiz_chunk_header_t *header) {
  chunk[OFFSET_SERIES] = header->series;
  chunk[OFFSET_CODEC] = header->codec;
  put_le16(chunk + OFFSET_PAYLOAD_SIZE, header->payload_size);
  put_le64(chunk + OFFSET_FIRST_TIME, header->first_time);
  chunk[OFFSET_RESTARTS] = (uint8_t)(header->restarts | (header->second_try ? SECOND_TRY_BIT : 0));

  uint32_t crc = speiz_crc32c(0, chunk, OFFSET_RESTARTS);
  crc = speiz_crc32c(crc, chunk + SPEIZ_CHUNK_HEADER_SIZE, header->payload_size);
  crc = speiz_crc32c(crc, chunk + OFFSET_RESTARTS, 1);
  put_le32(chunk + OFFSET_CRC, crc);
}

uint32_t speiz_chunk_size_on_flash(const speiz_flash_t *flash, uint16_t payload_size) {
  uint32_t size = SPEIZ_CHUNK_HEADER_SIZE + payload_size;
  uint32_t low_bits = flash->prog_size - 1u;
  return (size + low_bits) & ~low_bits;
}

bool speiz_chunk_fits(const speiz_flash_t *flash, uint16_t payload_size, uint32_t space) {
  return payload_size != 0 && payload_size != 0xFFFF &&
         speiz_chunk_size_on_flash(flash, payload_size) <= space;
}

static int add_payload_to_crc(const speiz_flash_t *flash, uint32_t block, uint32_t off,
                              uint32_t size, uint32_t *crc) {
  uint8_t buffer[CHECK_BUFFER_SIZE];

  while (size > 0) {
    uint32_t part = size < sizeof buffer ? size : sizeof buffer;
    if (flash->read(flash->ctx, block, off, buffer, part) != 0) {
      return -1;
    }
    *crc = speiz_crc32c(*crc, buffer, part);
    off += part;
    size -= part;
  }
  return 0;
}

speiz_chunk_state_t speiz_chunk_check(const speiz_flash_t *flash, uint32_t block, uint32_t off,
                                      speiz_chunk_header_t *header) {
  uint8_t bytes[SPEIZ_CHUNK_HEADER_SIZE];
  uint32_t space = flash->block_size - off;

  if (space < sizeof bytes) {
    return SPEIZ_CHUNK_NONE;
  }
  if (flash->read(flash->ctx, block, off, bytes, sizeof bytes) != 0) {
    return SPEIZ_CHUNK_READ_ERROR;
  }

  header->series = bytes[OFFSET_SERIES];
  header->codec = bytes[OFFSET_CODEC];
  header->payload_size = get_le16(bytes + OFFSET_PAYLOAD_SIZE);
  header->first_time = get_le64(bytes + OFFSET_FIRST_TIME) & SPEIZ_CHUNK_MAX_TIME;
  header->restarts = bytes[OFFSET_RESTARTS] & SPEIZ_CHUNK_MAX_RESTARTS;
  header->second_try = (bytes[OFFSET_RESTARTS] & SECOND_TRY_BIT) != 0;

  /* A CRC alone accepts some erased and zeroed flash, so the size has to make sense first. */
  if (!speiz_chunk_fits(flash, header->payload_size, space)) {
    return SPEIZ_CHUNK_NONE;
  }

  uint32_t crc = speiz_crc32c(0, bytes, OFFSET_RESTARTS);
  uint32_t payload_off = off + SPEIZ_CHUNK_HEADER_SIZE;
  if (add_payload_to_crc(flash, block, payload_off, header->payload_size, &crc) != 0) {
    return SPEIZ_CHUNK_READ_ERROR;
  }
  header->content_crc = crc;
  crc = speiz_crc32c(crc, bytes + OFFSET_RESTARTS, 1);
  return crc == get_le32(bytes + OFFSET_CRC) ? SPEIZ_CHUNK_VALID : SPEIZ_CHUNK_CORRUPT;
}
