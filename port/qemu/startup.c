/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern uint8_t data_start[], data_end[], data_in_flash[], bss_start[], bss_end[], stack_top[];

int main(void);
void initialise_monitor_handles(void);

static void reset(void) {
  memcpy(data_start, data_in_flash, (size_t)(data_end - data_start));
  memset(bss_start, 0, (size_t)(bss_end - bss_start));
  initialise_monitor_handles();
  exit(main());
}

static void fault(void) { abort(); }

__attribute__((section(".vectors"), used)) static const uintptr_t vectors[4] = {
    (uintptr_t)stack_top, (uintptr_t)reset, (uintptr_t)fault, (uintptr_t)fault};
