# fromage

A small time-series database written in C23.

## Build and test

```sh
cmake -S . -B build                        # Debug + ASan/UBSan by default
cmake --build build
ctest --test-dir build --output-on-failure
clang-format -i include/fromage/*.h src/*.c tests/*.c
```

Tests use [Criterion](https://github.com/Snaipe/Criterion) (`brew install criterion`).

Release build: `cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DFROMAGE_ENABLE_SANITIZERS=OFF`

## Libraries: mostly plain C

For a time-series database, the interesting parts are exactly the ones a library would do for you. The C library plus POSIX already covers what you need:

| Need                     | Use                                    |
| ------------------------ | -------------------------------------- |
| File I/O and durability  | `open`, `pread`, `pwrite`, `fsync` (POSIX) |
| Reading immutable blocks | `mmap`                                 |
| Concurrency, later       | `pthreads`, `<stdatomic.h>`            |
| Timing for benchmarks    | `clock_gettime(CLOCK_MONOTONIC)`       |

### Write these yourself, since they are the project

- **Gorilla compression:** delta-of-delta encoding for timestamps and XOR encoding for floats. It's the core time-series database technique, about 200 lines, and the most fun part.
- **Hash map** from label sets to series.
- **CRC32** for checksumming write-ahead log (WAL) records, about 20 lines.
- **Arena allocator** for series and labels.

### Worth knowing about, to add later only if needed

- **zstd or lz4:** general-purpose block compression on top of Gorilla, when you get to on-disk blocks.
- **xxHash:** a fast single-header hash if your own hash function becomes a bottleneck.
- **uthash, khash or stb_ds.h:** ready-made hash maps, if you'd rather not write one.

## Tools that matter more than libraries

- **Valgrind doesn't work on Apple Silicon.** The Debug build uses AddressSanitizer and UndefinedBehaviorSanitizer instead. For leak checks outside a sanitizer build, macOS has `leaks --atExit -- ./build/fromage-cli`.
- **`lldb`** is the debugger, and **Instruments** (part of Xcode) is the profiler.
- **`brew install llvm`** gets you `clang-tidy` and libFuzzer, which Apple clang doesn't include. Fuzzing your file-format and WAL parsers is very effective at finding bugs.
- **`hyperfine`** benchmarks command-line runs.

## Reading worth doing first

- **"Gorilla: A Fast, Scalable, In-Memory Time Series Database"** (Facebook, 2015): the compression scheme.
- **"Writing a Time Series Database from Scratch"** by Fabian Reinartz: the design of Prometheus's storage engine (TSDB v2), which closely matches what you're building.
- ***Database Internals*** by Alex Petrov, for when you reach storage layout and compaction.

## Next step

In-memory insert and query, with Criterion tests alongside.
