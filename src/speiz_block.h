/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_BLOCK_H
#define SPEIZ_BLOCK_H

#include "speiz.h"

#define SPEIZ_BLOCK_HEADER_SIZE 32u
#define SPEIZ_FORMAT_VERSION 1u /* goes up with every change, starting with speiz 0.1 */

/* The blocks form a ring. */
uint32_t speiz_block_after(const speiz_flash_t *flash, uint32_t block);

/* The block must be erased before. Only reading the header shows whether writing worked. */
void speiz_block_header_write(const speiz_flash_t *flash, uint32_t block,
                              const speiz_block_header_t *header);

/* Returns 1, 0 if the block is erased or damaged, or an error. Only a 1 changes `header`. */
int speiz_block_header_read(const speiz_flash_t *flash, uint32_t block,
                            speiz_block_header_t *header);

/* Moves `place` behind the header of the block with the next higher number, below `end_seq`.
 * Returns 1, 0 if there is none, or an error. */
int speiz_block_next(const speiz_flash_t *flash, speiz_place_t *place, uint32_t end_seq);

#endif
