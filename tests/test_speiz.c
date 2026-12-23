/* SPDX-License-Identifier: MIT */
#include "speiz.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_version_string_matches_header(void) {
  TEST_ASSERT_EQUAL_STRING(SPEIZ_VERSION_STRING, speiz_version());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_version_string_matches_header);
  return UNITY_END();
}
