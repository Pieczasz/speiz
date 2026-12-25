/* SPDX-License-Identifier: MIT */
#include "speiz.h"
#include "unity.h"

#include <stdio.h>

void setUp(void) {}
void tearDown(void) {}

static void test_version_string_matches_the_numbers(void) {
  char expected[16];
  snprintf(expected, sizeof expected, "%d.%d.%d", SPEIZ_VERSION_MAJOR, SPEIZ_VERSION_MINOR,
           SPEIZ_VERSION_PATCH);
  TEST_ASSERT_EQUAL_STRING(expected, speiz_version());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_version_string_matches_the_numbers);
  return UNITY_END();
}
