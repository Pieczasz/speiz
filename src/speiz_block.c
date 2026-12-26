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
  OFFSET_SCHEMA_HASH = 24,
  OFFSET_CRC = 28,
};

int speiz_block_header_write(const speiz_flash_t *flash, uint32_t block,
                             const speiz_block_header_t *header) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  bytes[OFFSET_MAGIC] = 'S';
  bytes[OFFSET_MAGIC + 1] = 'P';
  bytes[OFFSET_VERSION] = SPEIZ_FORMAT_VERSION;
  bytes[OFFSET_PROG_SIZE] = (uint8_t)flash->prog_size;
  put_le32(bytes + OFFSET_BLOCK_SIZE, flash->block_size);
  put_le32(bytes + OFFSET_BLOCK_SEQ, header->block_seq);
  put_le32(bytes + OFFSET_BOOT_ID, header->boot_id);
  put_le64(bytes + OFFSET_FIRST_TIME, header->first_time);
  put_le32(bytes + OFFSET_SCHEMA_HASH, header->schema_hash);
  put_le32(bytes + OFFSET_CRC, speiz_crc32c(0, bytes, OFFSET_CRC));
  return flash->prog(flash->ctx, block, 0, bytes, sizeof bytes);
}

speiz_block_state_t speiz_block_header_read(const speiz_flash_t *flash, uint32_t block,
                                            speiz_block_header_t *header) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  if (flash->read(flash->ctx, block, 0, bytes, sizeof bytes) != 0) {
    return SPEIZ_BLOCK_READ_ERROR;
  }
  if (bytes[OFFSET_MAGIC] != 'S' || bytes[OFFSET_MAGIC + 1] != 'P' ||
      GET_LE32(bytes + OFFSET_CRC) != speiz_crc32c(0, bytes, OFFSET_CRC)) {
    return SPEIZ_BLOCK_NONE;
  }
  if (bytes[OFFSET_VERSION] != SPEIZ_FORMAT_VERSION ||
      bytes[OFFSET_PROG_SIZE] != flash->prog_size ||
      GET_LE32(bytes + OFFSET_BLOCK_SIZE) != flash->block_size) {
    return SPEIZ_BLOCK_OTHER_FORMAT;
  }

  header->block_seq = GET_LE32(bytes + OFFSET_BLOCK_SEQ);
  header->boot_id = GET_LE32(bytes + OFFSET_BOOT_ID);
  header->first_time = get_le64(bytes + OFFSET_FIRST_TIME);
  header->schema_hash = GET_LE32(bytes + OFFSET_SCHEMA_HASH);
  header->crc = GET_LE32(bytes + OFFSET_CRC);
  return SPEIZ_BLOCK_VALID;
}
