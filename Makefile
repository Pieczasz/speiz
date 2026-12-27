# speiz developer Makefile (GNU make). Run `make help` for the list of targets.
#
# New files are picked up automatically:
#   src/*.c, src/*/*.c   the library
#   port/*.c             host backends (RAM fake flash); linked into tests only
#   tests/test_*.c       one Unity test program per file
#   tests/fuzz/fuzz_*.c  one libFuzzer program per file

BUILD        ?= build
CC           ?= cc
CXX          ?= c++
AR           ?= ar
NM           ?= nm
ARM_CC       ?= arm-none-eabi-gcc
ARM_SIZE     ?= $(patsubst %gcc,%size,$(ARM_CC))
CLANG_FORMAT ?= clang-format
CLANG_TIDY   ?= clang-tidy
QEMU         ?= qemu-system-arm
RUSTC        ?= rustc
FUZZ_CC      ?= clang
FUZZ_SECONDS ?= 60

# The tests notice memory errors and undefined behaviour. `make test SAN=` runs them without that.
SAN          ?= -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer

# Flash budget for the library on Cortex-M0+, in bytes (.text + .data of the object files).
SIZE_BUDGET  ?= 4800

STD      := -std=c99
WARN     := -Wall -Wextra -Wpedantic -Werror -Wshadow -Wconversion -Wdouble-promotion \
            -Wstrict-prototypes -Wmissing-prototypes -Wundef -Wvla
TESTWARN := -Wall -Wextra -Werror -Wshadow
ARMFLAGS := -mcpu=cortex-m0plus -mthumb -Os -ffunction-sections -fdata-sections

LIB_SRC  := $(wildcard src/*.c src/*/*.c)
PORT_SRC := $(wildcard port/*.c)
TEST_SRC := $(wildcard tests/test_*.c)
FMT_SRC  := $(wildcard include/*.h src/*.[ch] src/*/*.[ch] port/*.[ch] port/*/*.[ch] tests/*.[ch] tests/system/*.[ch] tests/fuzz/*.c tests/cpp/*.cpp)

L := $(BUILD)/lib
T := $(BUILD)/test
A := $(BUILD)/m0
Q := $(BUILD)/qemu
S := $(BUILD)/system
F := $(BUILD)/fuzz

L_OBJ := $(LIB_SRC:%.c=$(L)/%.o)
T_OBJ := $(LIB_SRC:%.c=$(T)/%.o) $(PORT_SRC:%.c=$(T)/%.o)
A_OBJ := $(LIB_SRC:%.c=$(A)/%.o)
T_BIN := $(TEST_SRC:tests/%.c=$(T)/%)
Q_RUN := $(TEST_SRC:tests/%.c=$(Q)/%.run)
F_RUN := $(patsubst tests/fuzz/%.c,$(F)/%.run,$(wildcard tests/fuzz/fuzz_*.c))

.PHONY: all lib test test-cpp test-rust test-readme test-m0 $(Q_RUN) test-system fuzz $(F_RUN) coverage size check-symbols format format-check lint ci clean help
.DEFAULT_GOAL := all
# Keep object files between runs instead of deleting them as intermediates.
.SECONDARY:

all: lib ## Build the library (same as `make lib`)

# ---------------------------------------------------------------- library (host, optimised)
lib: $(BUILD)/libspeiz.a ## Build build/libspeiz.a for the host

$(BUILD)/libspeiz.a: $(L_OBJ)
	@mkdir -p $(@D)
	@rm -f $@
	$(AR) rcs $@ $^

# Rust links position-independent programs, and not every compiler makes such code by default.
$(L)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(STD) $(WARN) -Os -fPIC -ffunction-sections -fdata-sections -Iinclude -MMD -MP -c $< -o $@

# ---------------------------------------------------------------- tests (host, sanitizers)
test: $(T_BIN) ## Build and run every tests/test_*.c, with ASan and UBSan
	@fail=0; for t in $(T_BIN); do echo "== $$t"; $$t || fail=1; done; \
	if [ $$fail -eq 0 ]; then echo "all test programs passed"; else echo "TEST FAILURES"; fi; exit $$fail

$(T)/test_%: $(T)/tests/test_%.o $(T)/tests/unity/unity.o $(T_OBJ)
	$(CC) $(SAN) $^ -o $@

$(T)/src/%.o: src/%.c
	@mkdir -p $(@D)
	$(CC) $(STD) $(WARN) -O1 -g $(SAN) -Iinclude -MMD -MP -c $< -o $@

$(T)/port/%.o: port/%.c
	@mkdir -p $(@D)
	$(CC) $(STD) $(WARN) -O1 -g $(SAN) -Iinclude -Isrc -MMD -MP -c $< -o $@

# Unity is third-party code: build it without our warning set.
$(T)/tests/unity/unity.o: tests/unity/unity.c
	@mkdir -p $(@D)
	$(CC) $(STD) -O1 -g -Itests/unity -MMD -MP -c $< -o $@

$(T)/tests/%.o: tests/%.c
	@mkdir -p $(@D)
	$(CC) $(STD) $(TESTWARN) -O1 -g $(SAN) -Iinclude -Isrc -Iport -Itests/unity -MMD -MP -c $< -o $@

# ---------------------------------------------------------------- C++
# C++11 is the oldest standard that Arduino cores use. Firmware is often built without exceptions.
test-cpp: $(BUILD)/libspeiz.a ## Check that a C++ program can use the library
	@mkdir -p $(BUILD)/cpp
	@for std in c++11 c++20; do \
	  $(CXX) -std=$$std -Wall -Wextra -Wpedantic -Werror -fno-exceptions -fno-rtti -Iinclude \
	    tests/cpp/use_speiz.cpp $< -o $(BUILD)/cpp/use_speiz && $(BUILD)/cpp/use_speiz || exit 1; \
	  echo "works from $$std"; \
	done

# ---------------------------------------------------------------- Rust
test-rust: $(BUILD)/libspeiz.a ## Check that a Rust program can use the library
	@mkdir -p $(BUILD)/rust
	@$(RUSTC) --edition 2021 -D warnings -L $(BUILD) -l static=speiz \
	  tests/rust/use_speiz.rs -o $(BUILD)/rust/use_speiz && $(BUILD)/rust/use_speiz
	@echo "works from Rust"

# ---------------------------------------------------------------- README
test-readme: $(BUILD)/libspeiz.a ## Check that the first program in README.md works
	@mkdir -p $(BUILD)/readme
	@sed -n '/^```c$$/,/^```$$/{/^```/d;p;}' README.md > $(BUILD)/readme/first.c
	@$(CC) $(STD) $(TESTWARN) -Wno-unused-parameter -Iinclude $(BUILD)/readme/first.c $< -o $(BUILD)/readme/first
	@test $$($(BUILD)/readme/first | wc -l) -eq 120
	@echo "the program in README.md reads back all 120 samples"

# ---------------------------------------------------------------- coverage (needs GCC 14 or newer)
coverage: ## Fail unless the tests reach 100% line, branch and MC/DC coverage of src/
	@sh tools/coverage.sh $(BUILD)/coverage

# ---------------------------------------------------------------- tests on a simulated Cortex-M0
test-m0: $(Q_RUN) ## Run the tests on a simulated Cortex-M0 board (QEMU, 256 KB flash, 16 KB RAM)

QEMU_M0 := $(QEMU) -M microbit -nographic -monitor none -serial none \
           -semihosting-config enable=on,target=native -kernel

$(Q_RUN): $(Q)/%.run: $(Q)/%.elf
	@timeout 60 $(QEMU_M0) $< </dev/null

M0_BUILD = $(ARM_CC) $(STD) $(TESTWARN) -mcpu=cortex-m0 -mthumb -Os -ffunction-sections -fdata-sections \
  -DUNITY_SUPPORT_64 -Iinclude -Isrc -Iport -Itests/unity --specs=nano.specs --specs=rdimon.specs \
  -nostartfiles -Wl,--gc-sections -T port/qemu/microbit.ld $(filter %.c,$^) -o $@
M0_FILES := $(LIB_SRC) port/qemu/startup.c port/qemu/microbit.ld $(wildcard include/*.h src/*.h port/*.h)

$(Q)/%.elf: tests/%.c tests/unity/unity.c $(PORT_SRC) $(wildcard tests/*.h) $(M0_FILES)
	@mkdir -p $(@D)
	$(M0_BUILD)

# ---------------------------------------------------------------- whole devices
test-system: $(S)/device.elf $(S)/pull_the_plug $(S)/ten_years ## Pull the plug of a simulated device 50 times, and let one work for ten years
	@timeout 60 $(S)/ten_years
	@cd $(S) && timeout 120 ./pull_the_plug $(QEMU_M0) device.elf </dev/null

$(S)/device.elf: tests/system/device.c tests/system/sensors.h $(M0_FILES)
	@mkdir -p $(@D)
	$(M0_BUILD)

$(S)/%: tests/system/%.c tests/system/sensors.h $(PORT_SRC) $(wildcard port/*.h) $(BUILD)/libspeiz.a
	@mkdir -p $(@D)
	$(CC) $(STD) $(TESTWARN) -O2 -Iinclude -Isrc -Iport $(filter %.c %.a,$^) -o $@

# ---------------------------------------------------------------- fuzzing (needs clang)
# Interesting inputs are kept in build/fuzz, so the next run continues from there.
fuzz: $(F_RUN) ## Try unusual inputs for FUZZ_SECONDS=60 each, `make -j4 fuzz` runs all at once

$(F_RUN): FUZZ_MAX_LEN = 1024
$(F)/fuzz_log.run $(F)/fuzz_speiz.run: FUZZ_MAX_LEN = 256 # many short stories find more than a few long ones

$(F_RUN): $(F)/%.run: $(F)/%
	@mkdir -p $<-inputs
	$< -max_total_time=$(FUZZ_SECONDS) -timeout=5 -max_len=$(FUZZ_MAX_LEN) -print_final_stats=1 \
	  -verbosity=0 -artifact_prefix=$(F)/ $<-inputs

# This one brings its own checksum.
$(F)/fuzz_flash: FUZZ_LIB_SRC = $(filter-out src/speiz_crc32c.c,$(LIB_SRC))
$(F)/%: FUZZ_LIB_SRC = $(LIB_SRC)

$(F)/%: tests/fuzz/%.c $(LIB_SRC) $(PORT_SRC) $(wildcard include/*.h src/*.h port/*.h tests/*.h)
	@mkdir -p $(@D)
	$(FUZZ_CC) $(STD) $(TESTWARN) -O1 -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
	  -Iinclude -Isrc -Iport $< $(FUZZ_LIB_SRC) $(PORT_SRC) -o $@

# ---------------------------------------------------------------- Cortex-M0+ size budget
size: $(A_OBJ) ## Cross-compile for Cortex-M0+ at -Os and check the flash budget (SIZE_BUDGET=4800)
	@$(ARM_SIZE) -t $(A_OBJ)
	@total=$$($(ARM_SIZE) -t $(A_OBJ) | awk 'END { print $$1 + $$2 }'); \
	echo "library flash (.text + .data, without libgcc helpers): $$total B of $(SIZE_BUDGET) B"; \
	[ "$$total" -le "$(SIZE_BUDGET)" ] || { echo "OVER BUDGET"; exit 1; }

$(A)/%.o: %.c
	@mkdir -p $(@D)
	$(ARM_CC) $(STD) $(WARN) $(ARMFLAGS) -Iinclude -MMD -MP -c $< -o $@

# ---------------------------------------------------------------- rules of the house
FORBIDDEN := malloc|calloc|realloc|free|aligned_alloc|printf|fprintf|sprintf|snprintf|puts|putchar|fopen|abort|exit

# Variables of its own would be lost in a deep sleep, so everything has to be in speiz_t.
check-symbols: $(BUILD)/libspeiz.a ## Fail if the library uses the heap or stdio, or has variables of its own
	@bad=$$($(NM) $< | grep -E ' (U ($(FORBIDDEN))|[BbCDdGgSs] .*)$$' || true); \
	if [ -n "$$bad" ]; then echo "the library must not use or have these:"; echo "$$bad"; exit 1; \
	else echo "no heap, no stdio and no variables in the library"; fi

format: ## Reformat the sources with clang-format
	$(CLANG_FORMAT) -i $(FMT_SRC)

format-check: ## Fail if a source file is not formatted
	$(CLANG_FORMAT) --dry-run --Werror $(FMT_SRC)

lint: ## Look for mistakes with clang-tidy
	$(CLANG_TIDY) --quiet $(LIB_SRC) $(PORT_SRC) -- $(STD) -Iinclude -Isrc -Iport

ci: format-check lint test test-cpp test-rust test-readme check-symbols size ## The quick checks. GitHub also runs test-m0, test-system, coverage, fuzz and CMake

clean: ## Remove the build directory
	rm -rf $(BUILD)

help: ## Show this list
	@grep -hE '^[a-z0-9-]+:.*## ' $(MAKEFILE_LIST) | awk -F ':.*## ' '{ printf "  %-14s %s\n", $$1, $$2 }'

-include $(L_OBJ:.o=.d) $(T_OBJ:.o=.d) $(A_OBJ:.o=.d) $(TEST_SRC:%.c=$(T)/%.d) $(T)/tests/unity/unity.d
