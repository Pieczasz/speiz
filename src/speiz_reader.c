/* SPDX-License-Identifier: MIT */
#include "speiz_reader.h"

/* Starts at the end of a block with number 0. Real numbers start at 1, so the oldest is next. */
void speiz_reader_init(speiz_reader_t *reader, const speiz_flash_t *flash) {
  *reader = (speiz_reader_t){.flash = flash, .place.off = flash->block_size};
}

/* Like speiz_chunk_find, but goes on in the next block. */
static int next_chunk(const speiz_flash_t *flash, speiz_place_t *place,
                      speiz_chunk_header_t *header) {
  int found;

  while ((found = speiz_chunk_find(flash, place, header)) == 0) {
    found = speiz_block_next(flash, place);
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
    found = next_chunk(reader->flash, &reader->place, &next);
  } while (found == 1 && is_second_copy(&next, &reader->chunk));

  if (found == 1) {
    reader->chunk = next;
  }
  return found;
}
