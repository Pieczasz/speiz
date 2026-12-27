/* SPDX-License-Identifier: MIT */
#include "speiz_block.h"

#include "speiz_bytes.h"
#include "speiz_crc32c.h"

enum {
  OFFSET_MAGIC = 0, /* "SP" */
  OFFSET_VERSION = 2,
  OFFSET_PROG_SIZE = 3,
  OFFSET_BLOCK_SIZE = 4,
  OFFSET_BLOCK_SEQ = 8,
  OFFSET_BOOT_ID = 12,
  OFFSET_FIRST_TIME = 16,
  OFFSET_RESERVED = 24, /* written as 0 and not read */
  OFFSET_CRC = 28,
};

uint32_t speiz_block_after(const speiz_flash_t *flash, uint32_t block) {
  return block + 1 < flash->block_count ? block + 1 : 0;
}

void speiz_block_header_write(const speiz_flash_t *flash, uint32_t block,
                              const speiz_block_header_t *header) {
  uint64_t aligned[SPEIZ_BLOCK_HEADER_SIZE / 8]; /* see the comment at `prog` in speiz.h */
  uint8_t *bytes = (uint8_t *)aligned;

  bytes[OFFSET_MAGIC] = 'S';
  bytes[OFFSET_MAGIC + 1] = 'P';
  bytes[OFFSET_VERSION] = SPEIZ_FORMAT_VERSION;
  bytes[OFFSET_PROG_SIZE] = (uint8_t)flash->prog_size;
  put_le32(bytes + OFFSET_BLOCK_SIZE, flash->block_size);
  put_le32(bytes + OFFSET_BLOCK_SEQ, header->block_seq);
  put_le32(bytes + OFFSET_BOOT_ID, header->boot_id);
  put_le64(bytes + OFFSET_FIRST_TIME, header->first_time);
  put_le32(bytes + OFFSET_RESERVED, 0);
  put_le32(bytes + OFFSET_CRC, speiz_crc32c(0, bytes, OFFSET_CRC));
  (void)flash->prog(flash->ctx, block, 0, bytes, sizeof aligned);
}

int speiz_block_header_read(const speiz_flash_t *flash, uint32_t block,
                            speiz_block_header_t *header) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  if (flash->read(flash->ctx, block, 0, bytes, sizeof bytes) != 0) {
    return SPEIZ_ERROR_FLASH;
  }
  if (bytes[OFFSET_MAGIC] != 'S' || bytes[OFFSET_MAGIC + 1] != 'P' ||
      GET_LE32(bytes + OFFSET_CRC) != speiz_crc32c(0, bytes, OFFSET_CRC)) {
    return 0;
  }
  if (bytes[OFFSET_VERSION] != SPEIZ_FORMAT_VERSION ||
      bytes[OFFSET_PROG_SIZE] != flash->prog_size ||
      GET_LE32(bytes + OFFSET_BLOCK_SIZE) != flash->block_size) {
    return SPEIZ_ERROR_FORMAT;
  }

  header->block_seq = GET_LE32(bytes + OFFSET_BLOCK_SEQ);
  header->boot_id = GET_LE32(bytes + OFFSET_BOOT_ID);
  header->first_time = get_le64(bytes + OFFSET_FIRST_TIME);
  header->crc = GET_LE32(bytes + OFFSET_CRC);
  return 1;
}

int speiz_block_next(const speiz_flash_t *flash, speiz_place_t *place, uint32_t end_seq) {
  uint32_t seq = place->block_header.block_seq;
  uint32_t next_seq = end_seq;
  uint32_t next = place->block;
  uint32_t block = place->block;

  do {
    speiz_block_header_t header;
    block = speiz_block_after(flash, block);
    int found = speiz_block_header_read(flash, block, &header);
    if (found < 0) {
      return found;
    }
    if (found == 1 && header.block_seq > seq && header.block_seq < next_seq) {
      next_seq = header.block_seq;
      next = block;
    }
  } while (block != place->block && next_seq != seq + 1);

  if (next_seq == end_seq) {
    return 0;
  }
  if (speiz_block_header_read(flash, next, &place->block_header) != 1) {
    return SPEIZ_ERROR_FLASH;
  }
  place->block = next;
  place->off = SPEIZ_BLOCK_HEADER_SIZE;
  return 1;
}
