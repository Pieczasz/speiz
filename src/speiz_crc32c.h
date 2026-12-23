/* SPDX-License-Identifier: MIT */
#ifndef SPEIZ_CRC32C_H
#define SPEIZ_CRC32C_H

#include <stddef.h>
#include <stdint.h>

/* Start with crc = 0. Pass the previous result to continue over more data. */
uint32_t speiz_crc32c(uint32_t crc, const void *data, size_t len);

#endif
