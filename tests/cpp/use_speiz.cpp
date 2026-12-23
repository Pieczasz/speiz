/* SPDX-License-Identifier: MIT */
#include "speiz.h"

#include <string.h>

struct Chip {
  uint8_t mem[64];
};

static int chip_read(void *ctx, uint32_t, uint32_t off, void *buf, uint32_t len) {
  memcpy(buf, static_cast<Chip *>(ctx)->mem + off, len);
  return 0;
}

int main() {
  Chip chip = {};
  chip.mem[3] = 42;

  speiz_flash_t flash = {};
  flash.ctx = &chip;
  flash.read = chip_read;
  flash.erase = [](void *, uint32_t) { return 0; };

  uint8_t byte = 0;
  bool ok = flash.read(flash.ctx, 0, 3, &byte, 1) == 0 && byte == 42 &&
            flash.erase(flash.ctx, 0) == 0 && strcmp(speiz_version(), SPEIZ_VERSION_STRING) == 0;
  return ok ? 0 : 1;
}
