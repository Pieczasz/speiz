/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_LOG_H
#define SPEIZ_LOG_H

#include "speiz_chunk.h"

/* How many blocks speiz_log_append starts for one chunk. */
#define SPEIZ_LOG_MAX_FAILED_BLOCKS 4u

/* Continues behind the newest chunk. Returns 0 or an error. */
int speiz_log_open(speiz_log_t *log, const speiz_flash_t *flash);

/* Saves a chunk, and opens the log before that if it is closed. Sets `boot_id` and `second_try`.
 * Returns 0, or an error if the chunk is not saved. If tries erase blocks for nothing, they get
 * rarer, so that a broken flash does not wear out. */
int speiz_log_append(speiz_log_t *log, speiz_chunk_header_t *header, const uint8_t *payload);

#endif
