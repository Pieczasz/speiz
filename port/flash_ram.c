/* SPDX-License-Identifier: MIT */
#include "flash_ram.h"

#include "speiz_bytes.h"

#include <assert.h>
#include <string.h>

static uint8_t *block_start(const speiz_flash_ram_t *ram, uint32_t block) {
  return ram->mem + (size_t)block * ram->block_size;
}

static bool is_erased(const uint8_t *bytes, uint32_t len) {
  for (uint32_t i = 0; i < len; i++) {
    if (bytes[i] != ERASED_BYTE) {
      return false;
    }
  }
  return true;
}

static int next_error(speiz_flash_ram_t *ram) {
  ram->last_error = ram->last_error == 1 ? -1 : 1;
  return ram->last_error;
}

static bool power_survives_one_unit(speiz_flash_ram_t *ram) {
  if (ram->cut_armed) {
    if (ram->units_until_cut == 0) {
      ram->powered = false;
      ram->cut_armed = false;
      return false;
    }
    ram->units_until_cut--;
  }
  return true;
}

static uint8_t random_byte(speiz_flash_ram_t *ram) {
  ram->tear_random ^= ram->tear_random << 13;
  ram->tear_random ^= ram->tear_random >> 17;
  ram->tear_random ^= ram->tear_random << 5;
  return (uint8_t)(ram->tear_random >> 11);
}

static void prog_half(speiz_flash_ram_t *ram, uint8_t *target, const uint8_t *data) {
  if (ram->tear_random == 0) {
    return;
  }
  for (uint32_t i = 0; i < ram->prog_size; i++) {
    target[i] &= (uint8_t)(data[i] | random_byte(ram));
  }
}

static void erase_half(speiz_flash_ram_t *ram, uint8_t *target) {
  if (ram->tear_random == 0) {
    return;
  }
  for (uint32_t i = 0; i < ram->block_size; i++) {
    target[i] |= random_byte(ram);
  }
}

static bool read_fails(speiz_flash_ram_t *ram) {
  if (!ram->read_error_armed) {
    return false;
  }
  if (ram->reads_until_error == 0) {
    ram->read_error_armed = false;
    return true;
  }
  ram->reads_until_error--;
  return false;
}

static bool is_silent(const speiz_flash_ram_t *ram) {
  return ram->silence_armed && ram->reads_until_silence == 0;
}

static bool is_deaf(const speiz_flash_ram_t *ram) {
  return is_silent(ram) && !ram->hears_in_silence;
}

static bool has_fault(const speiz_flash_ram_t *ram, uint32_t block, speiz_flash_ram_fault_t fault) {
  return block < 32 && (ram->broken_blocks >> block & 1u) != 0 && ram->fault == fault;
}

/* What speiz.h promises about every call. If speiz breaks it, the test program stops. */
static void check_range(const speiz_flash_ram_t *ram, uint32_t block, uint32_t off, uint32_t len) {
  assert(block < ram->block_count);
  assert(len <= 32);
  assert(off <= ram->block_size && len <= ram->block_size - off);
}

static void check_write(const speiz_flash_ram_t *ram, uint32_t off, const void *buf, uint32_t len) {
  assert((uintptr_t)buf % 8 == 0);
  assert(off / 32 == (off + len - 1) / 32);
  assert(off % ram->prog_size == 0 && len % ram->prog_size == 0);
}

static int ram_read(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  speiz_flash_ram_t *ram = ctx;

  check_range(ram, block, off, len);
  if (is_silent(ram)) {
    memset(buf, ram->silent_byte, len);
    return 0;
  }
  if (ram->silence_armed) {
    ram->reads_until_silence--;
  }
  if (!ram->powered || read_fails(ram)) {
    return next_error(ram);
  }
  memcpy(buf, block_start(ram, block) + off, len);
  return 0;
}

static int ram_prog(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  speiz_flash_ram_t *ram = ctx;
  const uint8_t *data = buf;

  check_range(ram, block, off, len);
  check_write(ram, off, buf, len);
  if (is_deaf(ram)) {
    return 0;
  }
  if (!ram->powered) {
    return next_error(ram);
  }

  uint8_t *target = block_start(ram, block) + off;
  if (ram->strict && !is_erased(target, len)) {
    return next_error(ram);
  }
  if (has_fault(ram, block, SPEIZ_FLASH_RAM_PROG_FAILS) ||
      (off > 0 && has_fault(ram, block, SPEIZ_FLASH_RAM_PROG_FAILS_BEHIND_THE_START))) {
    return next_error(ram);
  }

  ram->prog_calls++;
  for (uint32_t unit = 0; unit < len; unit += ram->prog_size) {
    if (!power_survives_one_unit(ram)) {
      prog_half(ram, target + unit, data + unit);
      return next_error(ram);
    }
    for (uint32_t i = unit; i < unit + ram->prog_size; i++) {
      target[i] &= data[i]; /* NOR flash can only turn 1 bits into 0 bits */
    }
    ram->prog_bytes += ram->prog_size;
  }
  if (has_fault(ram, block, SPEIZ_FLASH_RAM_PROG_STORES_A_WRONG_BIT)) {
    target[len - 1] ^= 0x01;
  }
  return 0;
}

static int ram_erase(void *ctx, uint32_t block) {
  speiz_flash_ram_t *ram = ctx;

  check_range(ram, block, 0, 0);
  if (is_deaf(ram)) {
    return 0;
  }
  if (!ram->powered || has_fault(ram, block, SPEIZ_FLASH_RAM_ERASE_FAILS)) {
    return next_error(ram);
  }
  if (has_fault(ram, block, SPEIZ_FLASH_RAM_ERASE_DOES_NOTHING)) {
    return 0;
  }
  if (!power_survives_one_unit(ram)) {
    erase_half(ram, block_start(ram, block));
    return next_error(ram);
  }
  memset(block_start(ram, block), 0xFF, ram->block_size);
  ram->erase_calls++;
  return 0;
}

void speiz_flash_ram_init(speiz_flash_ram_t *ram, speiz_flash_t *flash, uint8_t *mem,
                          uint32_t block_size, uint32_t block_count, uint16_t prog_size) {
  memset(ram, 0, sizeof *ram);
  ram->mem = mem;
  ram->block_size = block_size;
  ram->block_count = block_count;
  ram->prog_size = prog_size;
  ram->powered = true;
  ram->silent_byte = ERASED_BYTE;

  flash->ctx = ram;
  flash->block_size = block_size;
  flash->block_count = block_count;
  flash->prog_size = prog_size;
  flash->read = ram_read;
  flash->prog = ram_prog;
  flash->erase = ram_erase;

  for (uint32_t block = 0; block < block_count; block++) {
    ram_erase(ram, block);
  }
  ram->erase_calls = 0;
}

void speiz_flash_ram_cut_power_after(speiz_flash_ram_t *ram, uint32_t units) {
  ram->cut_armed = true;
  ram->units_until_cut = units;
}

void speiz_flash_ram_tear_on_cut(speiz_flash_ram_t *ram, uint32_t seed) { ram->tear_random = seed; }

void speiz_flash_ram_power_on(speiz_flash_ram_t *ram) {
  ram->powered = true;
  ram->cut_armed = false;
}

void speiz_flash_ram_fail_read_after(speiz_flash_ram_t *ram, uint32_t reads) {
  ram->read_error_armed = true;
  ram->reads_until_error = reads;
}

void speiz_flash_ram_go_silent_after(speiz_flash_ram_t *ram, uint32_t reads) {
  ram->silence_armed = true;
  ram->reads_until_silence = reads;
}

void speiz_flash_ram_break_blocks(speiz_flash_ram_t *ram, uint32_t blocks,
                                  speiz_flash_ram_fault_t fault) {
  ram->broken_blocks = blocks;
  ram->fault = fault;
}
