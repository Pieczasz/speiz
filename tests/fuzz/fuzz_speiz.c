/* SPDX-License-Identifier: MIT */
#include "../story.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size < MIN_STORY_SIZE) {
    return -1;
  }
  play(data, size);
  return 0;
}
