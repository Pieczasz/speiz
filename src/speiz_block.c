/* SPDX-License-Identifier: MIT */
#include "speiz_block.h"

#include "speiz_bytes.h"
#include "speiz_crc32c.h"

#include <string.h>

static const uint8_t MAGIC[4] = {'S', 'P', 'E', 'Z'};

enum {
  OFFSET_MAGIC = 0,
  OFFSET_MAJOR = 4,
  OFFSET_MINOR = 5,
  OFFSET_SETTINGS = 6,
  OFFSET_RESERVED = 7,
  OFFSET_BLOCK_SEQ = 8,
  OFFSET_BOOT_ID = 12,
  OFFSET_FIRST_TIME = 16,
  OFFSET_SCHEMA_HASH = 24,
  OFFSET_CRC = 28,
};

static uint32_t exponent_of(uint32_t power_of_two) {
  uint32_t exponent = 0;
  while (power_of_two > 1) {
    power_of_two >>= 1;
    exponent++;
  }
  return exponent;
}

static uint8_t settings_of(const speiz_flash_t *flash) {
  return (uint8_t)(exponent_of(flash->prog_size) << 5 | exponent_of(flash->block_size));
}

int speiz_block_header_write(const speiz_flash_t *flash, uint32_t block,
                             const speiz_block_header_t *header) {
  uint8_t bytes[SPEIZ_BLOCK_HEADER_SIZE];

  memcpy(bytes + OFFSET_MAGIC, MAGIC, sizeof MAGIC);
  bytes[OFFSET_MAJOR] = SPEIZ_FORMAT_MAJOR;
  bytes[OFFSET_MINOR] = SPEIZ_FORMAT_MINOR;
  bytes[OFFSET_SETTINGS] = settings_of(flash);
  bytes[OFFSET_RESERVED] = 0;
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
  uint32_t crc = get_le32(bytes + OFFSET_CRC);
  if (memcmp(bytes + OFFSET_MAGIC, MAGIC, sizeof MAGIC) != 0 ||
      crc != speiz_crc32c(0, bytes, OFFSET_CRC)) {
    return SPEIZ_BLOCK_NONE;
  }
  if (bytes[OFFSET_MAJOR] != SPEIZ_FORMAT_MAJOR) {
    return SPEIZ_BLOCK_UNSUPPORTED;
  }
  if (bytes[OFFSET_SETTINGS] != settings_of(flash)) {
    return SPEIZ_BLOCK_OTHER_SETTINGS;
  }

  header->block_seq = get_le32(bytes + OFFSET_BLOCK_SEQ);
  header->boot_id = get_le32(bytes + OFFSET_BOOT_ID);
  header->first_time = get_le64(bytes + OFFSET_FIRST_TIME);
  header->schema_hash = get_le32(bytes + OFFSET_SCHEMA_HASH);
  header->crc = crc;
  return SPEIZ_BLOCK_VALID;
}

/* The numbers wrap around. */
bool speiz_block_seq_newer(uint32_t a, uint32_t b) { return a != b && a - b < 0x80000000u; }
