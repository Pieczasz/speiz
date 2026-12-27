# speiz

A small C99 library that keeps compressed sensor history in a crash-safe ring on microcontroller
flash, until the device can upload it. No heap, no operating system, a few kilobytes of code.

**Status: early development.** The four functions in [`include/speiz.h`](include/speiz.h) work, but
so far only in simulation, not yet on a real chip. How to use them comes here next.

To read the code, start with [`docs/how-it-works.md`](docs/how-it-works.md).

## Who it is for

Battery-powered or remote devices that take readings every few seconds or minutes, are often
offline, and must not lose their history when the power fails.

Good to know before you plan around it:

- Samples that are still being collected in RAM are lost when the power fails. Only samples that
  were written to flash are safe.
- When the flash is full, the oldest block is erased, even if its data was never uploaded.
- Everything has been tested in simulation only, not yet on a real chip.
- It is not meant for very fast recording: erasing a flash block pauses saving.
- It works from C, C++ and Rust. Compile the `.c` files as C. C++ includes `speiz.h`, and Rust
  declares the functions as in `tests/rust/use_speiz.rs`.
- Values are 32-bit integers. Store 21.57 °C as 2157.
- There is room for 127 series, numbered from 0 to 126.
- The size of a flash block must be a power of two. Once there is data on the flash, keep all flash
  settings and the start address. speiz usually notices another `block_size` or `prog_size` and
  refuses to open, but it cannot notice the rest.
- Until version 1.0 the format on flash can change at any time. Then speiz refuses to open older
  data, and the flash has to be erased.
- Some chips, such as STM32L4 and STM32G4, raise an interrupt (NMI) when data is read that was half
  written during a power cut. Handle it in your firmware, because speiz reads such places again at
  every start.
- The checksums catch accidents, not tampering. Anyone who can reach the flash can read and change
  the data.

## Build and test

```sh
make test           # build and run every tests/test_*.c with ASan and UBSan
make                # build build/libspeiz.a
make test-m0        # run the same tests on a simulated Cortex-M0 board (needs QEMU)
make test-system    # pull the plug of a simulated device, let one work for ten years (needs QEMU)
make test-cpp       # check that a C++ program can use the library
make test-rust      # check that a Rust program can use the library
make coverage       # fail below 100% line, branch and MC/DC coverage (needs GCC 14 or newer)
make -j4 fuzz       # try unusual inputs for a minute (needs clang)
make size           # cross-compile for Cortex-M0+ and fail above 4,800 bytes
make check-symbols  # fail if the library uses malloc or printf, or has variables of its own
make format         # clang-format the sources
make lint           # look for mistakes with clang-tidy
make ci             # the quick checks, GitHub also runs the slower ones
make help
```

Needs `gcc` or `clang`, GNU `make`, `clang-format` and `clang-tidy`. `make test-cpp` needs a C++
compiler (`gcc-c++` on Fedora, `g++` on Debian and Ubuntu), `make test-rust` needs `rustc`.
`make size`, `make test-m0` and `make test-system` need the Arm toolchain, and the last two also
need QEMU:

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
| [`docs/how-it-works.md`](docs/how-it-works.md) | How speiz works, and in which order to read the files |
| [`docs/format.md`](docs/format.md) | Everything that speiz writes to flash, for programs that read it themselves |
| `docs/ideas/` | Ways to make speiz faster later |
| `examples/` | Still empty |

To add a test, create `tests/test_something.c` with its own `main` (copy `tests/test_speiz.c`).
To add library code, create a file under `src/`. Neither needs a Makefile change.

`CMakeLists.txt` exists for projects that pull speiz in with `add_subdirectory()`; it builds the
library only.

## Licence

MIT, see [LICENSE](LICENSE).
