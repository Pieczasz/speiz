/* SPDX-License-Identifier: MIT */
#include "speiz_reader.h"

/* Starts at the end of a block with number 0. Real numbers start at 1, so the oldest is next. */
void speiz_reader_init(speiz_reader_t *reader, const speiz_flash_t *flash) {
  *reader = (speiz_reader_t){.flash = flash, .place.off = flash->block_size, .end_seq = UINT32_MAX};
}

int speiz_reader_start(speiz_reader_t *reader, const speiz_log_t *log, uint32_t block_seq,
                       uint32_t off) {
  uint32_t block_count = log->flash->block_count;
  /* The place in front of the block, if no number was skipped. Then one read finds it. */
  uint32_t block = log->newest_block - (log->newest_seq - block_seq) - 1;

  if (block >= block_count) {
    block += block_count;
  }
  speiz_reader_init(reader, log->flash);
  reader->end_seq = log->newest_seq + 1;
  if (block < block_count) {
    reader->place.block = block;
  }
  if (block_seq > 0) {
    reader->place.block_header.block_seq = block_seq - 1;
  }
  int found = speiz_block_next(reader->flash, &reader->place, reader->end_seq);
  if (reader->place.block_header.block_seq == block_seq && off < log->flash->block_size) {
    reader->place.off = off & ~(log->flash->prog_size - 1u); /* where a chunk can start */
  }
  return found;
}

/* Like speiz_chunk_find, but goes on in the next block. */
static int next_chunk(speiz_reader_t *reader, speiz_chunk_header_t *header) {
  int found;

  while ((found = speiz_chunk_find(reader->flash, &reader->place, header)) == 0) {
    found = speiz_block_next(reader->flash, &reader->place, reader->end_seq);
    if (found != 1) {
      return found;
    }
  }
  return found;
}

static bool is_second_copy(const speiz_chunk_header_t *header, const speiz_chunk_header_t *last) {
  return header->second_try && header->series == last->series && header->samples == last->samples &&
         header->first_time == last->first_time && header->boot_id == last->boot_id &&
         header->payload_crc == last->payload_crc;
}

int speiz_reader_next(speiz_reader_t *reader) {
  speiz_chunk_header_t next;
  int found;

  do {
    found = next_chunk(reader, &next);
  } while (found == 1 && is_second_copy(&next, &reader->chunk));

  if (found == 1) {
    reader->chunk = next;
  }
  return found;
}
