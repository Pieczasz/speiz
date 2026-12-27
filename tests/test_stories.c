/* SPDX-License-Identifier: MIT */
#include "random.h"
#include "story.h"
#include "unity.h"

void setUp(void) { random_state = 1; }
void tearDown(void) {}

/* The fuzzer plays the same kind of stories, but chooses them itself. */
static void test_random_stories_keep_all_promises(void) {
  uint8_t story[100];

  for (uint32_t i = 0; i < 300; i++) {
    for (size_t k = 0; k < sizeof story; k++) {
      story[k] = (uint8_t)(next_random() >> 8);
    }
    play(story, sizeof story);
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_random_stories_keep_all_promises);
  return UNITY_END();
}
