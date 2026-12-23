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
  OFFSET_T_BASE = 16,
  OFFSET_SCHEMA_HASH = 24,
  OFFSET_CRC = 28,
};

static bool is_erased(const uint8_t *bytes, uint32_t len) {
  for (uint32_t i = 0; i < len; i++)
    if (bytes[i] != 0xFF)
      return false;
  return true;
}

void speiz_block_header_encode(const speiz_block_header_t *header,
                               uint8_t out[SPEIZ_BLOCK_HEADER_SIZE]) {
  memcpy(out + OFFSET_MAGIC, MAGIC, sizeof MAGIC);
  out[OFFSET_MAJOR] = SPEIZ_FORMAT_MAJOR;
  out[OFFSET_MINOR] = SPEIZ_FORMAT_MINOR;
  put_le16(out + OFFSET_RESERVED, 0);
  put_le32(out + OFFSET_BLOCK_SEQ, header->block_seq);
  put_le32(out + OFFSET_BOOT_ID, header->boot_id);
  put_le64(out + OFFSET_T_BASE, header->t_base);
  put_le32(out + OFFSET_SCHEMA_HASH, header->schema_hash);
  put_le32(out + OFFSET_CRC, speiz_crc32c(0, out, OFFSET_CRC));
}

speiz_block_state_t speiz_block_header_decode(const uint8_t in[SPEIZ_BLOCK_HEADER_SIZE],
                                              speiz_block_header_t *header) {
  if (is_erased(in, SPEIZ_BLOCK_HEADER_SIZE))
    return SPEIZ_BLOCK_ERASED;
  if (memcmp(in + OFFSET_MAGIC, MAGIC, sizeof MAGIC) != 0)
    return SPEIZ_BLOCK_CORRUPT;
  if (get_le32(in + OFFSET_CRC) != speiz_crc32c(0, in, OFFSET_CRC))
    return SPEIZ_BLOCK_CORRUPT;
  if (in[OFFSET_MAJOR] != SPEIZ_FORMAT_MAJOR)
    return SPEIZ_BLOCK_UNSUPPORTED;

  header->block_seq = get_le32(in + OFFSET_BLOCK_SEQ);
  header->boot_id = get_le32(in + OFFSET_BOOT_ID);
  header->t_base = get_le64(in + OFFSET_T_BASE);
  header->schema_hash = get_le32(in + OFFSET_SCHEMA_HASH);
  return SPEIZ_BLOCK_VALID;
}

/* The counter wraps, so "newer" means less than half the number range ahead. */
bool speiz_block_seq_newer(uint32_t a, uint32_t b) { return a != b && a - b < 0x80000000u; }
