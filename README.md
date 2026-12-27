# speiz

speiz keeps the history of sensors on a flash chip until the device can upload it. It is a small C99
library for microcontrollers. The history is compressed and survives power cuts. The library needs
no heap, no operating system and less than 5 KB of code.

**Status: early development.** Everything here works in simulation, but speiz has not run on a real
chip yet. Until version 1.0 the format on flash can change at any time.

## A first program

This is a whole program in three parts, and it also runs on a PC. Copy them into `first.c`, then run
`cc -std=c99 -Iinclude first.c src/*.c -o first && ./first`.

**Connect your flash.** speiz does not know your chip, so you write three functions for it. This one
is a fake chip in RAM. On a real device the functions send commands to the chip, or call the driver
that you already have. [`speiz.h`](include/speiz.h) says what they can rely on.

```c
#include "speiz.h"

#include <stdio.h>
#include <string.h>

static uint8_t chip[4][4096];

static int chip_read(void *ctx, uint32_t block, uint32_t off, void *buf, uint32_t len) {
  memcpy(buf, &chip[block][off], len);
  return 0; /* it worked */
}

static int chip_prog(void *ctx, uint32_t block, uint32_t off, const void *buf, uint32_t len) {
  memcpy(&chip[block][off], buf, len);
  return 0;
}

static int chip_erase(void *ctx, uint32_t block) {
  memset(chip[block], 0xFF, sizeof chip[block]);
  return 0;
}

static const speiz_flash_t flash = {
    .block_size = 4096, /* what one erase clears */
    .block_count = 4,
    .prog_size = 1, /* the smallest unit that can be written */
    .read = chip_read,
    .prog = chip_prog,
    .erase = chip_erase,
};
```

**Choose when samples are saved.** Until then they wait in `memory`, and a power cut loses them.
Here that is at most the last 15 minutes.

```c
enum { TEMPERATURE, HUMIDITY };

static uint8_t memory[300]; /* enough for these two */
static speiz_t history;

static const speiz_config_t config = {
    .flash = &flash,
    .memory = memory,
    .memory_size = sizeof memory,
    .save_after_time = 900, /* in seconds, because the times below are seconds */
};
```

**Add samples and read them back.** Every saved sample has an id. A server only has to remember the
last one that it got, then the next upload goes on behind it.

```c
int main(void) {
  speiz_sample_t samples[32];
  uint64_t last_id = 0;
  int count;

  /* Also finds the history again after a restart. A device can go on after SPEIZ_ERROR_FLASH. */
  if (speiz_open(&history, &config) != 0) {
    return 1;
  }
  for (uint64_t now = 0; now < 3600; now += 60) { /* one hour */
    speiz_add(&history, TEMPERATURE, now, 2157);  /* 21.57 degrees, only whole numbers work */
    speiz_add(&history, HUMIDITY, now, 40);
  }
  speiz_save(&history); /* what still waits, for example before a planned restart */

  while ((count = speiz_read(&history, last_id, samples, 32)) > 0) {
    for (int i = 0; i < count; i++) {
      printf("sensor %d, second %d: %d\n", (int)samples[i].series, (int)samples[i].time,
             (int)samples[i].value);
    }
    last_id = samples[count - 1].id;
  }
  return 0;
}
```

## How much may a power cut lose?

Samples that are saved together need much less flash. So this is the most important setting:

| `save_after_samples` | A power cut loses at most | Flash per sample | RAM per sensor | 1 MB is enough for |
|---|---|---|---|---|
| 1 | nothing | 13.4 bytes | 60 bytes | 18 days |
| 16 | 15 samples of each sensor | 1.9 bytes | 100 bytes | 4 months |
| 64 | 63 samples of each sensor | 1.1 bytes | 200 bytes | 7 months |
| 256 | 255 samples of each sensor | 0.9 bytes | 500 bytes | 8 months |

The last column is for three sensors with one sample per minute. For your device, divide the size of
the flash by the bytes per sample and by the samples per day. The other columns are measured with 92
real series, such as temperatures, water levels and motor currents. The flash is an average: calm
sensors need less, noisy ones up to 2 bytes more. For 1 of 10 sensors the RAM is not enough. That
costs a bit more flash, but no samples.

`save_after_time` limits the time instead, and you can also use both.
[`docs/how-to-use.md`](docs/how-to-use.md#saving) helps you choose.

When the flash is full, the oldest samples are overwritten, also if they were never uploaded.

## Is it the right choice?

speiz fits devices that take readings every few seconds or minutes, are often offline, and must not
lose their history when the power fails. Better take something else if

- **you may not lose a single sample.** speiz can do that, but then it needs as much flash as
  [FlashDB](https://github.com/armink/FlashDB), which has many more users.
- **you want to search on the device.** speiz reads in order, from a given sample on. It cannot look
  for a time or calculate an average yet.
- **you record hundreds of samples per second.** A call sometimes has to erase a block, and that
  takes 45 ms or more. So you would need a queue in front of speiz.
- **your values are text or floating point.** speiz stores 32-bit integers.
- **you have an SD card or NAND flash.** speiz is for NOR flash. That is the flash inside of most
  microcontrollers, and chips like the W25Q64.

## Read more

- [`docs/how-to-use.md`](docs/how-to-use.md): errors, uploading, deep sleep, interrupts, devices
  without a clock, and how long the calls take
- [`docs/how-it-works.md`](docs/how-it-works.md): what happens inside, and in which order to read
  the code
- [`docs/format.md`](docs/format.md): every byte that speiz writes to flash
- C++ includes `speiz.h`, and the `.c` files are still compiled as C. Rust declares the functions as
  in [`tests/rust/use_speiz.rs`](tests/rust/use_speiz.rs).

## Build and test

```sh
make test           # build and run every tests/test_*.c with ASan and UBSan
make                # build build/libspeiz.a
make test-m0        # run the same tests on a simulated Cortex-M0 board (needs QEMU)
make test-system    # pull the plug of a simulated device, let one work for ten years (needs QEMU)
make test-cpp       # check that a C++ program can use the library
make test-rust      # check that a Rust program can use the library
make test-readme    # check that the first program on this page works
make coverage       # fail below 100% line, branch and MC/DC coverage (needs GCC 14 or newer)
make -j4 fuzz       # try unusual inputs for a minute (needs clang)
make size           # cross-compile for Cortex-M0+ and fail above 4,800 bytes
make check-symbols  # fail if the library uses malloc or printf, or has variables of its own
make format         # clang-format the sources
make lint           # look for mistakes with clang-tidy
make ci             # the quick checks, GitHub also runs the slower ones
make help
```

This needs `gcc` or `clang`, GNU `make`, `clang-format` and `clang-tidy`. The C++ test needs a C++
compiler (`gcc-c++` on Fedora, `g++` on Debian and Ubuntu), and the Rust test needs `rustc`. Some
targets also need the Arm toolchain and QEMU:

```sh
# Fedora
sudo dnf install libasan libubsan clang-tools-extra                 # test, format, lint
sudo dnf install arm-none-eabi-gcc-cs arm-none-eabi-newlib          # size, test-m0, test-system
sudo dnf install qemu-system-arm-core                               # test-m0, test-system
sudo dnf install clang compiler-rt                                  # fuzz

# Debian, Ubuntu
sudo apt install gcc-arm-none-eabi libnewlib-arm-none-eabi          # size, test-m0, test-system
sudo apt install qemu-system-arm                                    # test-m0, test-system
```

## Layout

| Path | What goes there |
|---|---|
| `include/speiz.h` | The only public header |
| `src/` | The library. Every `.c` file here is built into `libspeiz.a` and counted against the size budget |
| `port/` | A fake flash in RAM, and start-up code for the simulated board. Only used by the tests |
| `tests/test_*.c` | One Unity test program per file; `make test` finds them by name |
| `tests/cpp/`, `tests/rust/` | One small program each that uses speiz from C++ and from Rust |
| `tests/system/` | A whole simulated device whose plug is pulled, and one that works for ten years |
| `tests/fuzz/` | Programs that let libFuzzer look for inputs that break speiz |
| `tests/unity/` | A copy of Unity 2.7.0, the test framework (MIT) |
| `tools/` | Scripts for development |
| `docs/` | The pages from above, and in `docs/ideas/` ways to make speiz faster later |
| `examples/` | Still empty |

To add a test, create `tests/test_something.c` with its own `main` (copy `tests/test_speiz.c`). To
add library code, create a file under `src/`. Neither needs a Makefile change.

`CMakeLists.txt` exists for projects that pull speiz in with `add_subdirectory()`; it builds the
library only.

## Licence

MIT, see [LICENSE](LICENSE).
