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
  OFFSET_RESERVED = 6,
  OFFSET_BLOCK_SEQ = 8,
  OFFSET_BOOT_ID = 12,
  OFFSET_FIRST_TIME = 16,
  OFFSET_SCHEMA_HASH = 24,
  OFFSET_CRC = 28,
};

void speiz_block_header_encode(const speiz_block_header_t *header,
                               uint8_t out[SPEIZ_BLOCK_HEADER_SIZE]) {
  memcpy(out + OFFSET_MAGIC, MAGIC, sizeof MAGIC);
  out[OFFSET_MAJOR] = SPEIZ_FORMAT_MAJOR;
  out[OFFSET_MINOR] = SPEIZ_FORMAT_MINOR;
  out[OFFSET_RESERVED] = 0;
  out[OFFSET_RESERVED + 1] = 0;
  put_le32(out + OFFSET_BLOCK_SEQ, header->block_seq);
  put_le32(out + OFFSET_BOOT_ID, header->boot_id);
  put_le64(out + OFFSET_FIRST_TIME, header->first_time);
  put_le32(out + OFFSET_SCHEMA_HASH, header->schema_hash);
  put_le32(out + OFFSET_CRC, speiz_crc32c(0, out, OFFSET_CRC));
}

speiz_block_state_t speiz_block_header_decode(const uint8_t in[SPEIZ_BLOCK_HEADER_SIZE],
                                              speiz_block_header_t *header) {
  if (memcmp(in + OFFSET_MAGIC, MAGIC, sizeof MAGIC) != 0 ||
      get_le32(in + OFFSET_CRC) != speiz_crc32c(0, in, OFFSET_CRC)) {
    return SPEIZ_BLOCK_NONE;
  }
  if (in[OFFSET_MAJOR] != SPEIZ_FORMAT_MAJOR) {
    return SPEIZ_BLOCK_UNSUPPORTED;
  }

  header->block_seq = get_le32(in + OFFSET_BLOCK_SEQ);
  header->boot_id = get_le32(in + OFFSET_BOOT_ID);
  header->first_time = get_le64(in + OFFSET_FIRST_TIME);
  header->schema_hash = get_le32(in + OFFSET_SCHEMA_HASH);
  header->crc = get_le32(in + OFFSET_CRC);
  return SPEIZ_BLOCK_VALID;
}

/* The counter wraps, so "newer" means less than half the number range ahead. */
bool speiz_block_seq_newer(uint32_t a, uint32_t b) { return a != b && a - b < 0x80000000u; }
