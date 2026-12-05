# fromage handbook

**Sources.** The sources were read in November 2026: Prometheus docs, Ganesh Vernekar's TSDB series, Grafana's out-of-order post, the Gorilla, Chimp, DDSketch, t-digest, LMDB and Pillai et al. papers, SQLite's design and testing docs, Dan Luu and the fsync-errors wiki, the Arrow specs, the C23, Criterion and libFuzzer docs, and the prior-art repositories.
- Facts taken from a source carry its name.
- Claims marked *(not verified)* come from general knowledge, not from a source read for this document.
- Compiler and tool claims marked *(verified)* were tested in November 2026: in Docker on Ubuntu 26.04, Fedora 45 and Alpine 3.24 (musl; aarch64 and emulated armv7), and on the Mac used to write this.

---

## Contents

1. [Goal and scope](#1-goal-and-scope)
2. [Already decided (by you)](#2-already-decided-by-you)
3. [Decisions to make](#3-decisions-to-make)
4. [Proposed architecture](#4-proposed-architecture)
5. [Proposed project layout](#5-proposed-project-layout)
6. [Phases: read → decide → build → test](#6-phases-read--decide--build--test)
7. [Reading list](#7-reading-list)
8. [C11 and C features: what to use and how](#8-c11-and-c-features-what-to-use-and-how)
9. [Testing strategy](#9-testing-strategy)
10. [Prior art](#10-prior-art)
11. [Glossary](#11-glossary)
12. [Decision log](#12-decision-log)
13. [Tooling: the bug-catching toolbox](#13-tooling-the-bug-catching-toolbox)

---

## 1. Goal and scope

### The pitch

**fromage is an embeddable time-series storage engine in C: one library, one database file (plus a write-ahead log), zero configuration. "The SQLite of time series."**

SQLite's own docs give the frame: SQLite "does not compete with client/server databases. SQLite competes with fopen()" (SQLite, *Appropriate Uses*). fromage competes with what people do today when they need local time-series storage:
- appending to a CSV file
- a hand-rolled ring buffer
- a SQLite table of `(ts, series, value)`, row-oriented, with no compression, retention or downsampling
- RRDtool's fixed round-robin files, which reject late data and can't compute correct percentiles

It does **not** compete with Prometheus, InfluxDB, VictoriaMetrics, ClickHouse or TimescaleDB.

### Who it's for (decided: see P1 and P2)

- **Primary:** embedded Linux devices that buffer telemetry locally before shipping it upstream: smart TVs, set-top boxes, edge gateways, IoT devices.
- **Also fine:** Linux CLI tools, services, test harnesses and benchmarks that record measurements.
- **Not targeted:** desktop apps, macOS, Windows.

### What makes it more than a compressed ring buffer (proposal)

These are the features nobody in the [prior art](#10-prior-art) combines in one C library:

1. **Labels.** Prometheus-style series identity (metric name plus label set) and label matchers.
2. **Late data.** Out-of-order and backfilled points are accepted, not rejected. This is what devices that go offline need.
3. **Bounded resources.** Hard caps on disk and memory, with predictable behavior at the cap: drop the oldest data, never crash or run out of memory.
4. **Correct percentiles after downsampling.** Rollups store mergeable sketches, so a p95 over last quarter is still right. You cannot average percentiles.
5. **Store-and-forward.** A built-in "everything since checkpoint X" export cursor, for shipping data upstream.
6. **Interop.** Export through the Arrow C Data Interface, so pandas, Polars and DuckDB can read results without copying.

### Goals (v1)

- Open a file and write a point in under five lines of C, with no config.
- Never corrupt data on crash or power loss; lose at most the last unsynced batch.
- Accept late and out-of-order points.
- Stay inside caller-set limits for disk and memory.
- Downsample without losing correct quantiles.
- Hand data to tools people already use.

### Non-goals (v1)

- A network server, clustering or replication. [tsink](#10-prior-art) shows how fast an embedded library drifts into a distributed server; it took about six months.
- A SQL engine or joins. DuckDB can do this on top of the Arrow export.
- Logs, traces or string values.
- Several writer processes on one file. (?)
- Users, auth, alerting or dashboards.

### Targets

| Target | Proposal |
|---|---|
| Compiled library size | under 500 KB |
| Dependencies | libc (plus POSIX) only |
| Minimum useful RAM | about 1 MB, capped by one setting |
| Series per file it's designed for | up to about 100k |
| Bytes per sample on regular data | under 2. Gorilla reports 1.37; Prometheus reports 1 to 2 |
| Platforms | Linux with glibc + musl, on x86-64, aarch64 and 32-bit ARMv7. Later Android (NDK) and WASM. Never macOS or Windows |

---

## Decided

| What | Decision | Notes |
|---|---|---|
| Name | **fromage**, prefix `fromage_` / `FROMAGE_` | Check PyPI/npm/GitHub for clashes before the first release |
| Language | **C11**, everywhere | C23 would exclude most embedded vendor toolchains. C11 builds with gcc 4.9+ (verified) and covers what the library needs. |
| Build | **CMake** (`CMAKE_C_STANDARD 23`, extensions off) | Already in `CMakeLists.txt` |
| Unit tests | **Criterion** | Already wired: `tests/test_fromage.c`. Packaged on Ubuntu (`libcriterion-dev`) and Homebrew; not on Alpine or Fedora |
| Positioning | **Library for embeeded devices / Linux** (TVs, set-top boxes, gateways) | [P1](#p1--positioning) |
| Platforms | **Linux only**: glibc + musl; x86-64, aarch64, 32-bit ARMv7. Android and WASM later. **No macOS, no Windows** | [P2](#p2--target-platforms), [E8](#e8--is-macos-still-a-supported-build) |
| Debug build | ASan + UBSan on by default, strict warnings | Already in `CMakeLists.txt` |

---

## 3. Decisions to make

Each decision lists:
- **Decide by:** the phase that needs it
- **Why it matters**
- **Options:** with trade-offs
- **Proposal:** what I'd pick and why
- **Your call:** for you to fill in

Many decisions only need an answer when their phase starts. Don't decide everything up front; [§6](#6-phases-read--decide--build--test) says when each one is due.

Groups: [P product](#p--product-and-scope) · [M data model](#m--data-model) · [W write semantics](#w--write-semantics) · [R read semantics](#r--read-semantics) · [D durability and storage](#d--durability-and-storage) · [C compression](#c--compression-and-chunks) · [I indexing](#i--indexing) · [S limits, retention and rollups](#s--limits-retention-and-rollups) · [A API and ABI](#a--api-and-abi) · [E engineering](#e--engineering)

### P — Product and scope

#### P1 · Positioning
**Why it matters:** every later trade-off (size vs features, durability vs speed) is decided by who the user is.

**Options:**
- **(a) Embedded library for edge, desktop and tools.** The SQLite model.
- **(b) Library plus optional server mode.** The tsink path.
- **(c) Microcontroller-class store.** The EmbedDB, loxdb and FlashDB space: no OS, raw flash, kilobytes of RAM.

**Proposal:** (a). (c) is already served by several C projects and forces fixed-size records with no labels. (b) is scope creep that kills a solo project.

**Your call:** ✅ **Decided (2026-11-22): (a), an embedded library aimed at embedded Linux devices.** Smart TVs and set-top boxes are the motivating example: the device embeds fromage to buffer its own telemetry. Edge gateways and other Linux devices fit the same model. Desktop is not a target for now.

#### P2 · Target platforms
**Why it matters:** the platform list drives the I/O layer, CI, and the language standard (P6).

**The decision:**

| Tier | Platforms | Meaning |
|---|---|---|
| **Supported** | **Linux** with **glibc and musl**, on **x86-64, aarch64 and 32-bit ARMv7** | built and tested in CI, bugs fixed, documented |
| **Next tier (later)** | Android through the NDK (bionic libc); WebAssembly through a custom VFS | planned once the core is stable |
| **Not supported** | **macOS, Windows**, and every other OS | no CI, no compat shims written for them, no promises. Patches welcome only if they cost nothing |

**Reasoning:**
- **Windows:** embedded devices don't run it. It would need its own VFS, sync and locking semantics, and different compiler conventions. All cost, no audience.
- **macOS:** development happens on Linux (a Linux laptop; Docker on the Mac until then). macOS isn't an embedded target, so supporting it would only add work.
- **Why this list of Linux variants:** "Linux on a TV" is several targets. The table below is from general knowledge, not verified this session; check the platform you care about before building for it.

  | How the TV runs code | What it means for fromage |
  |---|---|
  | Firmware / middleware (the manufacturer's or operator's own software, e.g. RDK set-top boxes) | native Linux, often with an old vendor toolchain. See the prebuilt-library note in [E6](#e6--distribution) |
  | Android TV / Google TV / Fire TV apps | Linux kernel, but Android's own libc (bionic) through the NDK |
  | webOS / Tizen apps | mostly web apps, so a native library would come in as WebAssembly |
  | Roku, Apple TV | out of scope: Roku apps can't ship native C, and Apple TV is Apple's OS |

- **musl** is common on small Linux systems (Alpine, OpenWrt, Buildroot configurations). Testing on it catches glibc-only assumptions early.
- **32-bit ARMv7** is still common on TVs and set-top boxes. Testing it catches `size_t` and `long` width bugs: on armv7 both are 4 bytes *(verified in an emulated Alpine container)*.

#### P3 · License
**Decide by:** before the code is public

**Options:**

| Option | For | Against |
|---|---|---|
| MIT | short, permissive, embeddable in commercial firmware | no patent grant |
| Apache-2.0 | patent grant | longer, NOTICE file obligations |
| Public domain / 0BSD | SQLite does this; zero friction | some companies' lawyers dislike public domain |
| GPL / AGPL | keeps derivatives open | kills embedding in commercial products, the main use case |

**Proposal:** MIT.

**Your call:** MIT

#### P4 · Hard targets
**Decide by:** Phase 0

**Why it matters:** numbers you can test against (size, RAM, bytes/sample) turn "is it small?" into a CI check.

**Proposal:** the table in [§1](#proposed-hard-targets). Add a CI step later that fails if the release `.a` exceeds the size target.

**Your call:** Agreed with the targets in the table 

#### P5 · Non-goals
**Decide by:** Phase 0

**Proposal:** the list in [§1](#proposed-non-goals-v1). Write it in the README so feature requests have something to bounce off.

**Your call:** Agreed with the non-goals for now.

#### P6 · Language standard and minimum compiler
**Decided (2026-11-22): C11 everywhere, replacing C23.**

**Why it matters:** fromage is meant to be compiled into firmware on TVs, set-top boxes and gateways. Their vendor SDKs often ship years-old compilers. A library its users can't compile doesn't get embedded.

**What was tested *(verified, November 2026)*:**
- A C11 test program compiles cleanly with `-std=c11 -Wall -Wextra -Wpedantic` on **gcc 4.9.4, 5.5, 7.5 and 9.5**. It used `_Static_assert`, `alignas`, anonymous unions, `_Generic`, `<stdatomic.h>`, `<stdbool.h>`, `__attribute__((warn_unused_result))` and `__builtin_clzll`.
- fromage's library and CLI sources compile cleanly with gcc 4.9 and the full warning set.
- **C17** is the same language as C11 (defect fixes only), but the `-std=c17` flag needs gcc 8+ (gcc 7.5 rejects it; 9.5 accepts it).
- **C23** needs a modern gcc or clang, and its library parts are missing from musl ([§8.2](#82-why-c11-and-what-was-verified)).

**Options:**

| Standard | Oldest gcc that builds it | For | Against |
|---|---|---|---|
| C99 | ~gcc 4.x | the widest reach (SQLite-level) | no `static_assert`, no `alignas`, no anonymous unions, no atomics |
| **C11** | **gcc 4.9 (verified)** | covers essentially every toolchain still in use; has everything the library needs | loses C23's conveniences; you write a few small helpers instead ([§8.3](#83-what-replaces-the-c23-features-you-would-have-used)) |
| C17 | gcc 8 (verified) | same as C11 | excludes gcc ≤ 7 for no gain |
| C23 | gcc 14+ / clang 18+ *(not verified)* | nicest to write | excludes most vendor SDKs; libc parts missing on musl |

**The decision:**
- **Library and CLI:** C11 (`CMAKE_C_STANDARD 11`, extensions off). Minimum compiler gcc 4.9, or any clang from the last decade *(old clang versions not tested)*.
- **Public header `fromage.h`:** C11 too, but proposed to also stay valid **C99 and C++** (wrapped in `extern "C"`), because users include it from their own code. That means no `_Generic` or C11-only syntax in the header.
- **Tests, tools, benchmarks, fuzzers:** C11 as well. That's one dialect to learn, and the same habits everywhere.
- **POSIX:** compile with `_POSIX_C_SOURCE=200809L` (set in `CMakeLists.txt`). Strict C11 otherwise hides `pread`, `fdatasync`, `clock_gettime` and `strdup` on glibc, and `strdup` and `clock_gettime` on musl *(verified)*.

### M — Data model

#### M1 · Who owns strings (metric names, label names, label values)
**Decide by:** Phase 2

**Why it matters:** the current API takes `const char *`. If the library keeps the caller's pointers, every caller must keep its strings alive forever.

**Options:**
- **(a) Copy and intern.** Each unique string is stored once in a per-database string table and referenced by a `uint32_t` id. Caller buffers are free as soon as the call returns.
- **(b) Copy per series.** Simpler, but duplicates `device="tv"` across thousands of series.
- **(c) Borrow caller pointers.** Fragile; rejected.

**Proposal:** (a). It turns label comparison into an integer compare and saves memory. Prometheus's index does the same: a symbol table where strings are stored once and referenced by index (Prometheus `index.md`). Crafting Interpreters' "Hash Tables" chapter shows exactly this interning technique.

Proposed lifetime: interned strings live until close. Strings returned by queries are valid until the cursor advances or is freed. Document the lifetime on every function that returns a pointer.

**Your call:** a

#### M2 · Series identity and canonical form
**Decide by:** Phase 2

**Why it matters:** `{a="1",b="2"}` and `{b="2",a="1"}` must be one series. Getting this wrong silently splits data.

**Prometheus facts:**
- A series is a metric name plus labels. Changing any label value, or adding or removing a label, creates a new series.
- "Labels with an empty label value are considered equivalent to labels that do not exist" (Prometheus *Data model*).

**Options for the canonical form:**
- **(a)** Sort labels by name using byte order (`memcmp`, never locale). Drop empty-valued labels. Reject duplicate names. Encode as length-prefixed bytes and hash to 64 bits.
- **(b)** As (a), but keep empty values as real values (diverges from Prometheus).

**Proposal:** (a). In the hash map, always confirm a hash hit with a full byte compare; never trust a 64-bit hash alone.

**Your call:** a, but need to research

#### M3 · Metric name: separate field or a label
**Decide by:** Phase 2

**Fact:** inside Prometheus the metric name is just a label, `__name__` (Prometheus *Data model*).

**Options:**
- **(a)** A separate `metric` argument in the API, stored internally as the `__name__` label.
- **(b)** Labels only, with `__name__` required.
- **(c)** A separate field everywhere.

**Proposal:** (a). The API is friendly, and internally "match on metric" is just a label matcher. The postings index needs no special case.

**Your call:** a

#### M4 · Name and value rules, and limits
**Decide by:** Phase 2

**Prometheus facts (*Data model*):**
- Metric names SHOULD match `[a-zA-Z_:][a-zA-Z0-9_:]*`; colons are reserved for recording rules.
- Label names SHOULD match `[a-zA-Z_][a-zA-Z0-9_]*`.
- Names starting with `__` are reserved for internal use.
- UTF-8 names are allowed since Prometheus 3.0, but the ecosystem lags.

**Options:**
- **(a)** Prometheus "SHOULD" rules, plus `.` so OpenTelemetry names like `http.server.duration` work.
- **(b)** Any UTF-8.
- **(c)** Strict Prometheus rules.

**Proposal:**
- Use (a). Values are opaque bytes without NUL and aren't validated in v1.
- Reserve the `__` prefix.
- Limits: 64 labels per series, names ≤ 255 bytes, values ≤ 4096 bytes.
- Validate characters with explicit byte ranges, not `isalpha()`, which depends on the locale.

**Your call:** a

#### M5 · Timestamp type and unit
**Decide by:** Phase 0 (it's in the public API)

**Why it matters:** the unit drives compression.
- Gorilla's delta-of-delta buckets were tuned for **second**-resolution data: `[-63,64]` in 7 bits, `[-255,256]` in 9, `[-2047,2048]` in 12, otherwise 32 bits. About 96% of timestamps compress to one bit (Gorilla §4.1.1).
- Regular intervals compress to one bit in *any* unit, because the delta-of-delta is 0.
- **Jitter** costs more bits in finer units. 1 ms of jitter is a delta-of-delta of 1,000,000 in nanoseconds, which needs about 21 bits.
- Gorilla's 32-bit escape can't hold a nanosecond delta-of-delta above about ±2.1 s. You'd need a 64-bit escape.

**Options:**

| Option | For | Against |
|---|---|---|
| `int64_t` **nanoseconds** | matches OpenTelemetry and Arrow `tsn:UTC`; covers years 1678–2262 *(not verified)*; users never choose | jittery data needs wider buckets; you design your own bucket widths |
| `int64_t` **milliseconds** | Prometheus does this, and its XOR chunk format can be studied directly | loses sub-ms precision; OTLP data must be divided |
| per-database unit, chosen at create time | best compression for each user | one more option, and conversions everywhere |

**Proposal:**
- Nanoseconds in the API, stored as nanoseconds.
- Design the delta-of-delta buckets for nanoseconds and measure them on synthetic data with realistic jitter (see the [benchmarks](#95-benchmarks)).
- Keep a 64-bit escape bucket.
- If measurements disappoint, a per-chunk "time quantum" (the GCD of the deltas) is a contained optimization for later.

**Your call:** Nanoseconds (we want precision in embedded devices), design the delta-of-delta buckets for nanoseconds and measure/test

#### M6 · Value types in v1
**Decide by:** Phase 0

**Options:**
- **(a) `double` only.**
- **(b) `double` + `int64_t`.**
- **(c)** (b) plus sketches/histograms.

**Proposal:**
- Start with (a), stored bit-exact, including NaN, ±Inf and −0.
- Give each series a value-type field from the start, so int64 and sketch types arrive later without breaking the format.
- Writing the wrong type returns an error.

**Your call:** a

#### M7 · One value per point, or several fields per point
**Decide by:** before Phase 6 freezes the chunk format

**Options:**
- **(a)** One value per series. The Prometheus model.
- **(b)** Several named fields per point. The InfluxDB model: `startup_ms`, `bitrate` and `rebuffers` in one row.

**Proposal:** (a). Multi-field data maps onto several series with a shared label set. It keeps chunks single-column and Gorilla-friendly.

**Your call:** a

#### M8 · Special float values and staleness
**Decide by:** Phase 5

**Facts:** Prometheus has a "stale NaN" marker with its own encoding in the XOR2 chunk format (Prometheus `chunks.md`).

**Options:**
- **(a)** Store every bit pattern exactly. NaN is just data, and there's no staleness concept.
- **(b)** Reserve one NaN payload as a "stale/absent" marker.

**Proposal:** (a) in v1. Aggregations follow IEEE rules: one NaN makes a sum NaN. Document it.

**Your call:** a

#### M9 · Cardinality cap
**Decide by:** Phase 2

**Why it matters:** the classic way to kill a time-series database is unbounded unique label values (user IDs, request IDs). tsink has a `cardinality_limit` that rejects new series.

**Options:**
- **(a)** A `max_series` option; creating a new series beyond it returns `FROMAGE_EFULL`.
- **(b)** No cap; rely on the memory limit.

**Proposal:** (a), with a generous default (e.g. 100k), because it's the cheapest guardrail you'll ever write.

**Your call:** a

### W — Write semantics

#### W1 · Out-of-order (late) points
**Decide by:** Phase 1 for the in-memory behavior, Phase 8 for on-disk behavior

**Why it matters:** this is a headline feature, and the hardest one to retrofit.

**Facts:**
- By default, Prometheus accepts only in-order samples less than an hour old.
- Grafana Mimir 2.2 added `out_of_order_time_window` (default 0, i.e. off), described in Grafana's 2022 post:
  - Each series keeps its last **30** out-of-order samples uncompressed, separate from the 120-sample in-order chunk.
  - At 30, they're compressed and flushed as an out-of-order chunk that may overlap other chunks.
  - Out-of-order samples go to a separate **write-behind log**, written *after* ingestion, because only then is it known whether a sample was out of order.
  - Queries merge overlapping chunks on the fly.
  - Out-of-order data is compacted right after the in-order data and may produce blocks that overlap existing ones.
  - Measured cost: up to +50% ingester CPU at high out-of-order rates, with no noticeable memory increase.
- EmbedDB and FlashDB reject non-increasing timestamps outright.
- tstorage accepts late points only within the two writable partitions.
- tsink keeps up to 8 open one-hour "partition heads" per series and merges overlaps in compaction.

**Options:**

| Option | For | Against |
|---|---|---|
| reject anything older than the series' newest point | trivial, fastest | fails the edge use case |
| accept within a configurable window (e.g. 1 h), reject older | bounded merge cost; Prometheus/Mimir approach | still rejects a device that was offline all day |
| accept anything | simplest to explain | unbounded overlap; queries and compaction must merge arbitrary overlapping chunks |

**Proposal:**
- **In memory (Phases 1–5):** accept anything. Insert in sorted position (binary search plus `memmove`). Correct first, fast later.
- **On disk (Phase 8):** an `ooo_window` option, defaulting to something generous (e.g. 24 h).
  - Points older than the series' sealed horizon go into a per-series out-of-order chunk.
  - Out-of-order chunks are flushed as separate, possibly overlapping chunks, merged at query time and rewritten during compaction.
  - Points older than the window are counted in stats and rejected per point, not per batch.
- Unlike Prometheus, fromage needs no separate write-behind log: every sample is already in the WAL before it's applied (D3), and replay re-classifies it.

Mimir's 30-sample out-of-order buffer is a good default to start from.

**Your call:** in memory accept everything, accept out of window and try to support it (i think it can be a common case for embeeded devices) proposal is good

#### W2 · Duplicate timestamp in the same series
**Decide by:** Phase 1

**Options:**
- **(a) Last write wins.** A retried upload is idempotent.
- **(b) First write wins.**
- **(c) Reject a duplicate with a different value.** *(not verified: believed to be Prometheus's behaviour)*
- **(d) Keep both.**

**Proposal:** (a). Retries and store-and-forward replays become harmless.

**Your call:** a, needs research

#### W3 · Batch atomicity
**Decide by:** Phase 4

**Options:**
- **(a)** A batch is one commit: all or nothing.
- **(b)** Each point is independent.
- **(c)** Explicit begin/commit transactions.

**Proposal:** (a).
- Validate the whole batch first; an invalid series fails the batch before anything is written.
- Then write one WAL record.
- Per-point "too old" drops (W1) are not failures. They're counted and reported.

**Your call:** a, research - I watched the video, should we use LSM trees?

#### W4 · Points older than retention
**Decide by:** Phase 9

**Proposal:** drop them silently and count them in `fromage_stats`, so one ancient point in a batch never fails a whole upload.

**Your call:** needs research 

#### W5 · How a writer names a series
**Decide by:** Phase 2

**Why it matters:** the current skeleton passes labels with every sample. Hashing labels on every point is the slowest possible hot path.

**Options:**
- **(a)** `series_get(labels) → handle` once, then `write(handle, ts, value)`.
- **(b)** Labels with every write (the current skeleton).
- **(c)** Both: (a) plus a convenience wrapper.

**Proposal:** (c). Handles are `uint32_t` refs, so they're cheap to store in caller structs.

**Your call:** reserach

### R — Read semantics

#### R1 · Range bounds
**Decide by:** Phase 1

**Options:**
- **(a)** Half-open `[from, to)`.
- **(b)** Closed `[from, to]`.

**Proposal:** (a). Adjacent queries never double-count, and bucket maths is simple. tsink also uses half-open ranges. Provide `FROMAGE_TS_MIN` and `FROMAGE_TS_MAX` for open-ended queries.

**Your call:** research

#### R2 · Aggregation bucket alignment
**Decide by:** Phase 7

**Options:**
- **(a)** Buckets aligned to multiples of `step` from the Unix epoch.
- **(b)** Buckets aligned to the query start.

**Proposal:** (a). Stored rollups and ad-hoc queries then always line up. Label each bucket with its start time.

Watch out: with negative timestamps, C's `%` rounds toward zero, so bucket-start maths needs a floor division. Write a test for it.

**Your call:** ____

#### R3 · How results come back
**Decide by:** Phase 1

**Options:**

| Option | For | Against |
|---|---|---|
| **pull cursor** (`next(cursor, &ts, &val)`) | caller controls the pace; easy to bind from Python/Go/WASM; maps onto the Arrow stream interface | slightly more API |
| **callback** (the current skeleton) | simple in C | awkward across language bindings; you can't stop early cleanly; re-entrancy questions |
| **Arrow stream only** | zero-copy for analytics | heavy for simple C use |

**Proposal:** a pull cursor as the core, with Arrow export built on top of it later.

**Your call:** pull cursor

#### R4 · Label matchers in v1
**Decide by:** Phase 7

**Facts (Ganesh Vernekar, Part 5):**
- Prometheus has `=`, `!=`, `=~` and `!~`.
- Negative matchers are computed as subtraction from the positive set, so a query needs at least one positive matcher.

**Options:**
- **(a)** `=` and `!=` only.
- **(b)** Plus regex.

**Proposal:** (a). Regex needs a regex engine (a dependency, or a project of its own). Keep the "at least one positive matcher" rule.

**Your call:** ____

#### R5 · Aggregations and counter semantics
**Decide by:** Phase 7

**Proposal:**
- Aggregations: `count`, `sum`, `min`, `max`, `avg`, `last`, then `rate` and `increase` for counters.
- Counter semantics: treat a decrease as a counter reset, and do no extrapolation to bucket edges. Prometheus's extrapolation is famously confusing.
- Document the exact formulas in `docs/QUERY.md`.

**Your call:** ____

#### R6 · What a query sees while writes happen
**Decide by:** Phase 7

**Options:**
- **(a)** A snapshot at cursor creation.
- **(b)** Whatever is there as the cursor advances.

**Proposal:** (a). Sealed chunks are immutable anyway. A cursor pins the head state it saw (the sample count per series at creation). This also matters later for threading (A6).

**Your call:** ____

### D — Durability and storage

#### D1 · Files on disk
**Decide by:** Phase 4

**Options:**

| Option | For | Against |
|---|---|---|
| **main file + `-wal` sidecar** | SQLite does this in WAL mode; simple main-file design | two files the user must keep together. SQLite warns that separating the WAL from its database can lose committed transactions (*Write-Ahead Logging*) |
| **one file**, log region inside it | best UX | much harder: log space management inside the file |
| **a directory** of segment and block files (Prometheus, tsink, tstorage) | retention = `unlink`; crash safety by write-new-then-rename; easiest | not "one file"; rename and directory-fsync subtleties (*Files are hard*) |

**Proposal:** main file + `-wal` sidecar. It keeps the SQLite feel. A true single file can come later if anyone asks.

**Your call:** ____

#### D2 · How the main file is structured
**Decide by:** Phase 6

**Options:**

| Option | How it works | For | Against |
|---|---|---|---|
| **(a) Pages + copy-on-write + two header slots** (LMDB-style) | never overwrite live pages; write new pages, fsync, then write the older of two header slots with a higher sequence number and a checksum, fsync | atomic checkpoints, no undo log, readers always see a consistent state | needs a freelist; freed pages can't be reused until the fallback header no longer references them |
| **(b) Append-only blocks + trailer** (like Prometheus's index TOC at the end of a file) | append each checkpoint's blocks and a new trailer; recovery finds the last valid trailer | simplest crash story | the file only grows; retention needs a rewrite or compaction step |
| **(c) Directory of immutable block files** | each checkpoint writes a new block file, then renames it into place | the easiest of all; Prometheus-proven | gives up one-file (see D1) |

**Facts (Howard Chu's MDB/LMDB paper):**
- Pages 0 and 1 are meta pages used alternately. A commit writes the *older* one, and readers use the newer one.
- New pages reuse free pages first, then append.
- Freed page IDs are stored in a free-list keyed by transaction ID. They are reused only once that transaction is older than every active reader.
- **Pillai et al. found LMDB's one crash vulnerability:** it relies on a 106-byte pointer write being atomic. A checksummed header slot avoids depending on that: a torn slot fails its check, and you fall back to the other.

**Proposal:** (a). It's the design that delivers "one file with bounded size", which is part of the pitch.

Key rule to write down: pages freed by checkpoint N are still referenced by the header written at checkpoint N−1, which is the fallback if N's header is torn. They become reusable only after checkpoint N+1 commits. This is LMDB's rule, with "the fallback header" in place of "the oldest reader". If (a) feels like too much at Phase 6, (c) is a legitimate stepping stone, because the block format inside is the same.

**Your call:** ____

#### D3 · WAL record model and framing
**Decide by:** Phase 4

**Facts:**
- Prometheus logs **logical** records: a `Series` record once per new series (ref plus labels), then `Samples` records (ref, timestamp, value), with the series record logged before samples that use it (Ganesh Part 2; `wal.md`).
- Prometheus frames records in 32 KiB pages with first/middle/last fragment types, borrowed from LevelDB.
- SQLite's WAL frames carry two **salt** values copied from the WAL header plus a cumulative checksum. On reset the salts change, so leftover frames from before the reset are never replayed (SQLite *Database File Format* §4).

**Options for framing:**
- **(a)** Simple: `[length][type][crc32c][payload]` per record.
- **(b)** LevelDB/Prometheus 32 KiB pages with fragments.

**Proposal:**
- Logical records: `SERIES`, `SAMPLES`, and later `CHECKPOINT_DONE`.
- Framing (a), plus a WAL header holding a random salt and a sequence number, with each record's CRC seeded by the salt.
- Replay stops at the first record with a bad length, CRC or salt, and treats it as the torn end.
- A length field must be range-checked before it is trusted. Never allocate `length` bytes straight from disk.

**Why this matters (Pillai et al., OSDI 2014):**
- No tested file system made multi-block appends atomic.
- Several modes allow a "size-atomicity failure": the file grows, but the new region holds garbage.
- LevelDB's log recovery mishandled exactly that garbage tail, *even with checksums enabled*, and returned errors for keys that shouldn't exist.
- The recovery path is code that rarely runs, so it needs the most tests (§9.4).

**Your call:** ____

#### D4 · Checksum algorithm
**Decide by:** Phase 4

**Options:**

| Option | For | Against |
|---|---|---|
| **CRC32C (Castagnoli)** | Prometheus uses it for chunks; hardware-accelerated on x86 and ARMv8; strong for this purpose | needs a table or intrinsics (about 20–40 lines for a table version) |
| SQLite's Fibonacci-weighted sum | tiny | weaker; input must be a multiple of 8 bytes |
| xxHash/XXH3 | very fast | a dependency or a big file; a hash, not designed as an error-detecting code |

**Proposal:** CRC32C, table-driven first, hardware later if a benchmark says so.

**Your call:** ____

#### D5 · Sync modes and defaults
**Decide by:** Phase 4

**Facts:**
- SQLite has `FULL` (sync the WAL every commit) and `NORMAL` (only checkpoints sync: "consistent" but not durable) (*Write-Ahead Logging*).
- Drives can reorder writes and some ignore flush commands (*Files are hard*; Apple's `fsync(2)` page says the same about drives in general). Every protocol assumes the device honours flushes; write that assumption down.
- Embedded devices usually store data on eMMC or SD flash. Each fsync costs latency and wears the flash, which is one more reason to default to `NORMAL`.

**Options:**
- **(a)** `FULL` / `NORMAL` / `OFF`, default `NORMAL`.
- **(b)** The same, default `FULL`.

**Proposal:**
- Use (a): `NORMAL` syncs at checkpoints and at most every ~200 ms. A power cut can lose a fraction of a second, but never corrupts.
- On Linux, use `fdatasync` for the WAL and data file (it skips metadata such as modification times, so it's cheaper) and `fsync` on the directory after creating files. Confirm `fdatasync`'s guarantees in `man 2 fdatasync` before relying on it.

**Your call:** ____

#### D6 · What happens when fsync fails
**Decide by:** Phase 4

**Facts ("fsyncgate", PostgreSQL wiki):**
- On Linux an fsync error may be reported only once. The dirty pages may already be dropped, so a retried fsync can "succeed" while data is gone.
- PostgreSQL now PANICs on fsync failure.
- Darwin invalidates the buffers.

**Options:**
- **(a)** Poison the handle: every later call returns `FROMAGE_EIO` until close and reopen, which replays the WAL.
- **(b)** Retry.

**Proposal:** (a). Never retry an fsync.

**Your call:** ____

#### D7 · Page size and page checksums
**Decide by:** Phase 6

**Proposal:**
- 4096-byte pages.
- Every page carries a CRC32C, so corruption is detected on read, not returned silently. SQLite doesn't checksum its main file pages; it "assumes that the data it reads is exactly the same data that it previously wrote" (*Atomic Commit*). That's a gap you can close cheaply.
- Each header slot fits in one 512-byte sector. Never overwrite the slot written last.

**Your call:** ____

#### D8 · `pread`/`pwrite` or `mmap`
**Decide by:** Phase 6

**Options:**

| Option | For | Against |
|---|---|---|
| **explicit reads through the VFS** + a small page cache | works on WASM and embedded targets; I/O errors are return codes; fault injection works | you write a page cache |
| **mmap** (Prometheus, tsink, LMDB) | zero-copy, the OS manages the cache | I/O errors become `SIGBUS`; bypasses the VFS; a stray pointer writes straight into the file (SQLite *How To Corrupt*) |

**Proposal:** explicit reads in the core. mmap can be an optional VFS later.

**Your call:** ____

#### D9 · When to checkpoint
**Decide by:** Phase 6

**Facts:** SQLite auto-checkpoints at 1000 WAL pages (about 4 MB), inside the commit that crosses the threshold, so that commit is slow (*Write-Ahead Logging*).

**Proposal:**
- Checkpoint when the WAL exceeds N bytes (default 4 MB), when the memory limit is near, on close, and on an explicit `fromage_checkpoint()`.
- Keep it synchronous in v1; a background thread can come with A6.

**Your call:** ____

#### D10 · Byte order and encoding
**Decide by:** Phase 4

**Proposal:**
- Little-endian on disk.
- Every field goes through `put_u32le` / `get_u64le`-style helpers built on byte shifts or `memcpy`.
- **Never** cast a byte buffer to a struct pointer: that breaks alignment on ARM, endianness on big-endian targets, and C's aliasing rules.

**Your call:** ____

#### D11 · Format versioning
**Decide by:** Phase 6

**Facts:** SQLite has separate read and write version bytes. If the write version is newer, open read-only; if the read version is newer, refuse. It also has an application ID, and reserved space that must be zero (*Database File Format*).

**Proposal:**
- Copy all of that: magic `FROMAGE\0`, read version, write version, reserved bytes that must be zero.
- Before 1.0 anything may change. At 1.0 the format is frozen, with golden-file tests guarding it (see [§9.2](#92-unit-and-golden-tests)).

**Your call:** ____

#### D12 · Two handles or processes on one file
**Decide by:** Phase 6

**Facts (SQLite *How To Corrupt*):**
- POSIX advisory locks are dropped by **any** `close()` of the file in the process. Two copies of a library in one app can corrupt each other.
- Using a connection across `fork()` corrupts.

**Proposal:**
- v1: one handle per file per process.
- Take an exclusive lock (`flock`, or an OFD lock on Linux) at open and fail with `FROMAGE_EBUSY` if it's held.
- Document "don't fork with an open handle".
- Refuse file descriptors 0–2, as SQLite does since 3.8.1. A stray `fprintf(stderr, …)` once overwrote a SQLite database that had been handed fd 2.

**Your call:** ____

### C — Compression and chunks

#### C1 · Timestamp encoding
**Decide by:** Phase 5

**Facts (Gorilla §4.1.1):**
- The first timestamp is stored as a 14-bit delta from a 2-hour-aligned block start.
- Each later timestamp stores the delta-of-delta `D = (tₙ − tₙ₋₁) − (tₙ₋₁ − tₙ₋₂)`:
  - `0` if D = 0
  - `10` + 7 bits for [−63, 64]
  - `110` + 9 bits for [−255, 256]
  - `1110` + 12 bits for [−2047, 2048]
  - otherwise `1111` + 32 bits
- Prometheus widens the buckets for milliseconds and uses a 64-bit escape (`chunks.md` says a value takes 1–68 bits; read `tsdb/chunkenc/xor.go` for exact widths).
- tstorage uses varint delta-of-delta instead of fixed buckets.

**Options:**
- **(a)** Gorilla-style prefix buckets, re-tuned for nanoseconds, with a 64-bit escape.
- **(b)** Zig-zag varint delta-of-delta: simpler, slightly bigger.
- **(c)** Adaptive per chunk (fixed-step / delta-varint / delta-of-delta), as tsink does.

**Proposal:**
- (a). Store the first timestamp in full (varint or 8 bytes), not as a 14-bit offset.
- Pick bucket widths from measurements on your own synthetic data.
- (b) is a fine first version if you want something working sooner.

**Your call:** ____

#### C2 · Value encoding
**Decide by:** Phase 5

**Facts (Gorilla §4.1.2):**
- The first value is stored raw. Then XOR with the previous value:
  - `0` if equal (51% of values in Facebook's data)
  - `10` + meaningful bits, reusing the previous leading/trailing window
  - `11` + 5 bits of leading-zero count + 6 bits of meaningful-bit length + the bits
- Measured: 1.37 bytes/point with 2-hour blocks.

**Chimp (Liakos et al., VLDB 2022):**
- On their datasets, XORs rarely have more than 6 trailing zeros or more than 30 leading zeros, and identical consecutive values were uncommon. Facebook's data was the opposite: 51% identical. **Your data decides which codec wins; benchmark both.**
- Chimp uses four 2-bit flags:
  - `00`: identical
  - `01`: more than 6 trailing zeros → a 3-bit leading-zero code + a 6-bit length + the centre bits
  - `10`: same leading-zero code as before → the remaining bits
  - `11`: new leading-zero code → a 3-bit code + the remaining bits
- The 3-bit leading-zero code stands for {0, 8, 12, 16, 18, 20, 22, 24}.
- **Chimp128** XORs with whichever of the last 128 values shares the most trailing bits, found through a 2^14-entry lookup table (about 33 KB).
- Averages on time series, bits/value: Gorilla 47.79, Chimp 43.57, Chimp128 26.44. That's about 9.6% and 40% better than Gorilla. Compression speed is similar or faster.
- The paper's prose and its Algorithm 2 disagree on whether the `11` case stores a length. Follow the pseudocode and check against the reference code at github.com/panagiotisl/chimp.

**Known implementation traps** *(not verified against the paper; common knowledge from implementations)*:
- 5 bits can't hold a leading-zero count above 31, so clamp it.
- 6 bits can't hold a length of 64, so encode 64 as 0.

**Options:**
- **(a)** Gorilla XOR exactly as the paper says.
- **(b)** Chimp.
- **(c)** Decimal-to-integer conversion then integer coding, VictoriaMetrics-style (*not verified*: the article couldn't be fetched).

**Proposal:** (a) first, because it's the reference everything else is measured against. Write it so the codec is a chunk "encoding" byte. Then try Chimp (encoding 2) and Chimp128 (encoding 3) once you have benchmarks. That's a great experiment, not a v1 requirement.

**Your call:** ____

#### C3 · When to cut a chunk
**Decide by:** Phase 5

**Facts:**
- Prometheus cuts a head chunk at 120 samples or when it reaches the chunk/block range boundary, 2 h by default (Ganesh Part 1).
- Gorilla found blocks longer than 2 h give diminishing returns (Gorilla Figure 6).
- tsink seals at 2048 points.

**Options:**
- **(a)** 120 samples or a time boundary.
- **(b)** A byte budget (e.g. 1 KiB).
- **(c)** Both.

**Proposal:** (a): 120 samples, or the chunk would cross a block boundary. Benchmark 120 against 240 and 480 later.

**Your call:** ____

#### C4 · General-purpose compression on top
**Decide by:** after Phase 9

**Options:**
- **(a)** None.
- **(b)** Optional zstd or lz4 per block.

**Proposal:** (a). It's a dependency, and Gorilla already does most of the work. Revisit with numbers.

**Your call:** ____

### I — Indexing

#### I1 · Hash map design
**Decide by:** Phase 2

**Facts (Crafting Interpreters, "Hash Tables"):**
- Open addressing with linear probing is cache-friendly.
- Grow at a 0.75 load factor; the author calls the number "somewhat arbitrary", so tune it.
- Deletions leave tombstones, and the count includes tombstones.
- Resizing re-inserts every entry.

**Options:**
- **(a)** Open addressing + linear probing, power-of-two capacity.
- **(b)** Robin Hood hashing.
- **(c)** Separate chaining.

**Proposal:** (a). You need no deletion in v1 (series aren't deleted), so no tombstones yet.

**Your call:** ____

#### I2 · Hash function
**Decide by:** Phase 2

**Options:**
- **(a) FNV-1a 64-bit:** about 5 lines, weak but fine with a full compare.
- **(b) wyhash / rapidhash:** public domain, fast, vendor one file.
- **(c) Write your own.**

**Proposal:** (a) now, behind one function, and swap it if a benchmark shows hashing matters. The full-compare rule (M2) makes hash quality a speed concern, not a correctness one.

**Your call:** ____

#### I3 · Postings representation
**Decide by:** Phase 7

**Facts:** Prometheus stores postings as sorted 4-byte series refs and intersects or merges them lazily (`index.md`; Ganesh Part 5). tsink uses bitmaps.

**Options:**
- **(a)** Sorted `uint32_t` arrays.
- **(b)** Bitmaps or roaring bitmaps.

**Proposal:** (a). Simple and fast at 100k series. Merge-intersect is about 15 lines.

**Your call:** ____

#### I4 · Persist the index, or rebuild it at open
**Decide by:** Phase 6

**Options:**
- **(a)** Persist only the series table. Rebuild postings and the hash map in memory at open.
- **(b)** Persist postings too, like Prometheus's block index.

**Proposal:** (a). At 100k series a rebuild takes milliseconds, and it removes a whole on-disk structure and its crash story. Measure open time in the benchmarks to keep yourself honest.

**Your call:** ____

### S — Limits, retention and rollups

#### S1 · Retention clock
**Decide by:** Phase 9

**Facts:** Prometheus measures time retention from the max time of the newest persistent block, not from wall-clock time, and deletes only whole blocks once they're entirely expired (Ganesh Part 6).

**Options:**
- **(a)** Relative to the newest sample in the database.
- **(b)** Relative to wall-clock time.

**Proposal:** (a). Deterministic and testable, and it doesn't wipe data when an edge device boots with its clock at 1970.

**Your call:** ____

#### S2 · Retention granularity
**Decide by:** Phase 9

**Proposal:** whole blocks only, as Prometheus does. A block (e.g. 2 h) is dropped only when entirely expired. That makes retention nearly free: just free its pages.

**Your call:** ____

#### S3 · What the size limit counts, and does the file shrink?
**Decide by:** Phase 9

**Facts:** Prometheus's size retention counts the WAL and head chunks but can only delete blocks, so total size can exceed the limit if it's set too low. Prometheus recommends setting it to 80–85% of the disk (*Storage* docs).

**Options:**
- **(a)** The limit covers main file + WAL. Drop the oldest blocks until under it, and truncate free pages at the end of the file at checkpoint.
- **(b)** Live pages only.

**Proposal:** (a). Document that the real ceiling is the limit plus one checkpoint's worth of slack.

**Your call:** ____

#### S4 · Memory limit behaviour
**Decide by:** Phase 9

**Facts:** tsink "parks" writers when over budget, polling every 10 ms, and errors after 30 s.

**Options:**
- **(a)** One `memory_limit` covering head + page cache + string table. Approaching it forces an early checkpoint; if that's still not enough, return `FROMAGE_EFULL`.
- **(b)** Block the caller.

**Proposal:** (a). A library should never block its caller unexpectedly.

**Your call:** ____

#### S5 · Which quantile sketch for rollups
**Decide by:** Phase 10

**Facts:**
- **DDSketch:** bucket `i` holds values in (γ^(i−1), γ^i] with γ = (1+α)/(1−α). Any quantile estimate is within relative error α. Two sketches with the same γ merge "by simply summing up the buckets that share an index". If the bucket count is capped, collapse the *lowest* buckets first, so high quantiles stay accurate. With α = 1%, 2048 buckets cover 80 µs to 1 year (DDSketch paper).
- **Prometheus native histograms and OTel exponential histograms** use the same log-bucket idea with base 2^(2^−scale). Halving the resolution merges neighbouring buckets exactly ("perfect subsetting"). OTel index = Prometheus index − 1.
- **t-digest (Dunning & Ertl, 2019):** clusters (centroids, a mean and a weight) whose size is limited by a scale function with compression δ. At most about δ clusters, and very accurate at extreme quantiles: single-digit ppm at q ≤ 0.001 with 50–60 centroids.
  - Merging is weaker than for DDSketch. A merged digest isn't the same as one built from all the data at once, and rigorous error bounds are hard. Their experiments needed "stratified" merging (sub-digests at 2× δ) to avoid losing accuracy.
  - The DDSketch paper calls it only "one-way mergeable", with high relative error on heavy-tailed data.
  - Serialised size: under 500–800 bytes.

**Options:**
- **(a) DDSketch** with any γ.
- **(b) DDSketch with γ = 2^(2^−scale)** (e.g. scale 6, α ≈ 0.54%). Same guarantee, plus lossless downscaling and Prometheus/OTel compatibility.
- **(c) t-digest.**
- **(d) Fixed-bucket histogram.**

**Proposal:** (b). Merging is index-wise addition, exact and order-independent, which is exactly what rollups merged at query time need.

**Your call:** ____

#### S6 · How rollup tiers are declared
**Decide by:** Phase 10

**Proposal:**
- Declare tiers once in the options, e.g. raw for 7 d, 1-minute for 90 d, 1-hour forever.
- Each rollup bucket stores count, sum, min, max, last and a sketch.
- Rollups are computed at checkpoint from sealed data, so late data inside the out-of-order window still lands in the right bucket.

**Your call:** ____

### A — API and ABI

#### A1 · Error model
**Decide by:** Phase 0

**Options:**
- **(a)** Every function returns `int`: 0 or a negative `enum fromage_err` (`ENOMEM`, `EINVAL`, `EIO`, `ECORRUPT`, `EFULL`, `ETYPE`, `ENOTFOUND`, `EBUSY`, `EDONE`). Add `fromage_errmsg(db)` for detail and `fromage_strerror(code)`.
- **(b)** Return pointers or values, with errno.
- **(c)** Return result structs.

**Proposal:** (a), with `FROMAGE_NODISCARD` (see [§8.3](#83-what-replaces-the-c23-features-you-would-have-used)) on every function that returns an error. The library never `abort()`s, `exit()`s or prints because of user input or file contents. `assert` is only for internal invariants.

**Your call:** ____

#### A2 · Handles
**Decide by:** Phase 0

**Proposal:**
- Opaque pointer types (`fromage_db`, `fromage_cursor`), each with a matching `_close` or `_free`.
- Series handles are plain `uint32_t` refs.
- The caller never calls `free()` on anything fromage allocated.

**Your call:** ____

#### A3 · Options struct evolution
**Decide by:** Phase 0

**Options:**
- **(a)** The options struct's first field is its `size`, so the library can tell old callers from new.
- **(b)** Versioned init function.
- **(c)** Key/value setters.

**Proposal:** (a). `NULL` options means all defaults.

**Your call:** ____

#### A4 · Allocator hooks
**Decide by:** Phase 1

**Why it matters:** this is how you test out-of-memory paths. SQLite's OOM testing swaps in a malloc that fails on the Nth call and loops N = 1, 2, … until the operation succeeds (*How SQLite Is Tested*).

**Proposal:**
- Optional `malloc`, `realloc` and `free` hooks plus a context pointer, from day one.
- All internal allocation goes through one checked wrapper.
- `realloc(p, 0)` is implementation-defined in C11 (and undefined in C23), so the wrapper must handle size 0 itself.

**Your call:** ____

#### A5 · VFS (pluggable I/O)
**Decide by:** Phase 4

**Facts (SQLite *VFS*):** SQLite separates the VFS (open, delete, access, randomness, time) from file methods (read, write, truncate, sync, size, lock, close). Shims wrap other VFSes, including fault injection (`test_vfs`) and a checker that faults if the database is written before the journal is synced (`test_journal`).

**Proposal:**
- A small table of function pointers: open, close, read-at, write-at, sync, truncate, size, lock, unlock, delete.
- A POSIX default.
- An **in-memory VFS** and a **fault-injecting shim** for tests, built in the same phase. They make every crash and I/O-error test possible.

**Your call:** ____

#### A6 · Threading
**Decide by:** v1: Phase 0; concurrency: after Phase 9

**Options:**
- **(a)** A handle is not thread-safe; the caller serialises access.
- **(b)** One writer plus many readers with an internal lock.
- **(c)** Fully concurrent.

**Proposal:** (a) for v1. Keep sealed chunks immutable, so (b) can be added later with a lock around the head only.

**Your call:** ____

#### A7 · Symbol visibility and naming
**Decide by:** Phase 0

**Proposal:**
- Public symbols are `fromage_*` / `FROMAGE_*`, marked with a `FROMAGE_API` macro.
- Internal non-static functions are `fmg_*`.
- Build with `-fvisibility=hidden`, so only `FROMAGE_API` symbols are exported.
- This also makes the amalgamation (E6) collision-free.

**Your call:** ____

#### A8 · Store-and-forward export
**Decide by:** Phase 11

**Options:**
- **(a)** Every committed batch gets a monotonically increasing sequence number. `export_since(seq)` returns everything written after it, and the caller acks by storing the last sequence it shipped.
- **(b)** Time-based ("since timestamp T"). Wrong with late data.

**Proposal:** (a).

**Your call:** ____

### E — Engineering

#### E1 · Where the public header lives
**Decide by:** Phase 0

**Options:**
- **(a)** `include/fromage.h`: one header, SQLite-style, friendly to the amalgamation.
- **(b)** `include/fromage/fromage.h`: the current layout; namespaced and good for multiple headers.

**Proposal:** (a). There will only ever be one public header.

**Your call:** ____

#### E2 · Module granularity
**Decide by:** Phase 0

**Options:**
- **(a)** One `.c` per concern (strtab, hashmap, series, head, wal, chunk, …), each with its own test file.
- **(b)** A few big files.

**Proposal:** (a). Each phase then touches a small, predictable set of files, and each module is testable alone.

**Your call:** ____

#### E3 · Code style
**Decide by:** Phase 0

**Current state:** `.clang-format` is LLVM with 2-space indent and 100 columns. The earlier design doc suggested 4 spaces.

**Proposal:** pick one now, run `clang-format` in CI, and never discuss it again.

**Your call:** ____

#### E4 · Test framework
**Decided:** Criterion. See [§9](#9-testing-strategy) for how to use it.

#### E5 · CI
**Decide by:** Phase 0

**Proposal:** GitHub Actions, with the matrix following P2:

| Job | Where | What |
|---|---|---|
| glibc x86-64, gcc + clang | Ubuntu 26.04 container | Debug + ASan/UBSan, Release + hardening, analyzers |
| glibc aarch64 | native arm64 runner or QEMU | tests |
| musl x86-64 + aarch64 | Alpine container | build + tests. Alpine doesn't package Criterion *(verified)*, so the image builds Criterion from source, or tests are skipped there at first (see E10) |
| musl or glibc **armv7** (32-bit) | QEMU (`--platform linux/arm/v7`; works in Docker on your Mac, *verified*) | build + tests: catches 32-bit `size_t`/`long` bugs |
| fuzz corpus replay | Ubuntu, clang | every push |

Later: Android NDK build, WASM build, big-endian via QEMU (s390x). Never: macOS, Windows.

**Your call:** ____

#### E6 · Distribution
**Decide by:** Phase 12

**Facts:** SQLite ships as an "amalgamation": every source concatenated into one `sqlite3.c` plus `sqlite3.h`. That makes deployment one file, and lets the compiler inline across modules for 5–10% faster code (*Amalgamation*).

**Proposal:**
- A small script or CMake target that produces `fromage.c` + `fromage.h`. It's easy if A7 is followed.
- **Prebuilt static libraries** (`libfromage.a` + `fromage.h`) for each architecture/libc pair in P2.
  - With C11 (P6) vendors can compile fromage themselves on gcc 4.9+. Prebuilt libraries are a convenience for those who'd rather not, or whose toolchain is older still. They can *link* a prebuilt library because fromage's interface is plain C.
  - Build against musl, or the oldest glibc you support, so the binary runs on old systems.

**Your call:** ____

#### E7 · Language bindings
**Decide by:** Phase 12

**Proposal:**
1. Python first (cffi), because that's where analytics users are.
2. Then Go (cgo) and Rust (a `-sys` crate).
3. Then WASM.

**Your call:** ____

#### E8 · Is macOS still a supported build?
**Decided (2026-11-22): no.**

Development happens on Linux (a Linux laptop; Docker on the Mac until then). macOS gets no CI, no shims and no build promises.

The small `compat.h` still exists, but for **musl** (and later Android), not macOS: see [P6](#p6--language-standard-and-minimum-compiler). If it happens to make macOS build too, that's a side effect, not a commitment.

**Your call:** ✅ Linux only.

#### E9 · Which analysis tools run where
**Decide by:** Phase 0 (set up early: tools are cheapest on a small codebase)

**Proposal:** the toolbox in [§13](#13-tooling-the-bug-catching-toolbox):
- Every build: warnings, ASan + UBSan (non-recovering), clang-format.
- Pre-push: clang-tidy, `gcc -fanalyzer`.
- CI: everything above, plus cppcheck, MSan and Valgrind jobs, a hardened Release build, the fuzz corpus, and coverage nightly.

**Your call:** ____

#### E10 · Dev container
**Decide by:** Phase 0

**Options:**
- **(a)** A Dockerfile in the repo, Ubuntu 26.04 LTS based (packages Criterion; verified).
- **(b)** Fedora 45 (newer compilers: gcc 16.2, clang 23.1.5, glibc 2.44), but no Criterion package, so you'd build Criterion from source.
- **(c)** Use your laptop's distro directly.

**Proposal:**
- (a), also used as the CI image. The same container on the Mac (until the laptop arrives) and in CI removes "works on my machine". On the laptop, either use the container or install the same packages. Package list in [§13.9](#139-dev-container-and-presets).
- Add a second, **Alpine (musl)** image for P2's musl testing. Alpine has gcc 15.2 but no Criterion package *(verified)*, so that image builds Criterion from source.
- Make tests a CMake option (`FROMAGE_BUILD_TESTS`). Today `CMakeLists.txt` *requires* Criterion, so the library can't even be configured where Criterion is missing.

**Your call:** ____

---

## 4. Proposed architecture

Everything in this section follows from the **Proposals** above. If you choose differently, change this section to match.

### 4.1 Big picture

```text
                 caller
                   │  fromage_series_get(labels) → ref
                   │  fromage_write_batch(points)
                   ▼
   ┌───────────────────────────────┐
   │ validate batch                │
   │ series lookup: strtab +       │
   │ hash map (canonical labels)   │
   └───────────────┬───────────────┘
                   │ 1. append one WAL record (len, type, crc, payload)
                   │    sync per sync mode
                   ▼
   ┌───────────────────────────────┐        ┌──────────────────────┐
   │ HEAD (memory)                 │        │  metrics.fmg-wal     │
   │  per series:                  │◀───────│  replayed on open    │
   │   open chunk (Gorilla)        │        └──────────────────────┘
   │   sealed chunks (immutable)   │
   │   out-of-order buffer         │
   └───────────────┬───────────────┘
                   │ 2. checkpoint: write sealed chunks + series table +
                   │    block directory to FREE pages, fsync,
                   │    write older header slot, fsync, reset WAL
                   ▼
   ┌───────────────────────────────────────────────────────────┐
   │ metrics.fmg   [hdr A][hdr B][series][blockdir][chunks…][free…]│
   └───────────────────────────────────────────────────────────┘
                   ▲
                   │ 3. query: postings → series refs → blocks overlapping
                   │    [from,to) → decode chunks via page cache → merge
                   │    with head + OOO → cursor / aggregation / Arrow
                 caller
```

### 4.2 Data model

| Term | Meaning |
|---|---|
| **Series** | metric name (`__name__`) + sorted labels; internal `uint32_t` ref |
| **Sample / point** | `(int64_t ts_ns, double value)` |
| **Chunk** | up to 120 samples of one series, never crossing a block boundary, compressed, immutable once sealed |
| **Block** | all chunks for one aligned time window (e.g. 2 h); the unit of retention |
| **Head** | the in-memory state for recent data: open chunks, sealed-but-unflushed chunks, out-of-order buffers |

### 4.3 Write path

1. Validate the whole batch: series refs exist and types match.
2. Append one WAL record and sync according to the sync mode. **The batch is durable once its WAL record is synced.**
3. Apply it to the head: in-order points go to the open chunk, late points to the out-of-order buffer, and duplicates overwrite.
4. When a chunk fills or crosses a block boundary, seal it and queue it for the next checkpoint.
5. If WAL size or memory crosses its threshold, checkpoint.

**Series creation is logged too** (a `SERIES` record before the first `SAMPLES` record that uses it), so replay rebuilds refs exactly. This is the Prometheus rule (Ganesh Part 2).

### 4.4 Checkpoint (crash-safe ordering)

1. Write sealed chunks, the new series table and the new block directory to **free** pages. Never overwrite a page that the current header references.
2. `fsync` (or `F_FULLFSYNC`) the main file.
3. Write the **older** header slot: higher sequence number, pointers, the WAL position covered, and a checksum.
4. `fsync` again.
5. Reset the WAL: new salt, then truncate or rewind. If the WAL file was (re)created, fsync the directory.

On open, use the header slot with a valid checksum and the highest sequence number. Then replay WAL records newer than the position that header covers. A crash at any step leaves either the old state or the new state.

### 4.5 Read path

1. Resolve matchers to series refs through postings: intersect for AND, subtract for `!=`.
2. For each series, find blocks overlapping `[from, to)`.
3. Decode only those chunks, through the page cache.
4. Merge with head and out-of-order data; on a duplicate timestamp the newest write wins.
5. Stream raw points, or bucket them (epoch-aligned, half-open) for aggregates.

### 4.6 On-disk main file (sketch; the real spec goes in `docs/FORMAT.md`)

| Region | Contents |
|---|---|
| Header A (page 0), Header B (page 1) | magic `FROMAGE\0`, read/write format versions, page size, sequence number, pointers to series table / block directory / freelist, covered WAL position, reserved zero bytes, checksum. Each fits in 512 bytes |
| Series table pages | per ref: value type + canonical label encoding (string ids or raw bytes) |
| Block directory pages | per block: time range, and per series its chunk locations with min/max ts (delta-encoded, like Prometheus's index) |
| Chunk pages | chunk header (series ref, min ts, max ts, count, encoding byte, CRC32C) + bitstream |
| Freelist pages | page numbers free to reuse, tagged with the checkpoint that freed them |

Every page carries a CRC32C. **Write the byte-level spec in `docs/FORMAT.md` before writing the code that reads or writes it**, in the shape of SQLite's *Database File Format*: a field table, then one subsection per field.

### 4.7 Memory

The memory budget is:
- the head (chunk size × active series)
- the page cache (fixed size)
- the string table and hash map
- postings, rebuilt at open

One `memory_limit` caps the total. Approaching it forces a checkpoint.

### 4.8 Error handling inside the library

- Every allocation is checked.
- Every length or offset read from disk is range-checked, and checked for overflow with the checked-arithmetic helpers ([§8.3](#83-what-replaces-the-c23-features-you-would-have-used)) before use.
- A corrupt record returns `FROMAGE_ECORRUPT` and never crashes.
- An fsync error poisons the handle (D6).

---

## 5. Proposed project layout

### Where you are now

```text
fromage/
├── CMakeLists.txt            C11 + _POSIX_C_SOURCE, warnings, ASan+UBSan in Debug, Criterion via find_library
├── .clang-format             LLVM, 2-space, 100 cols
├── README.md
├── HANDBOOK.md               this document
├── include/fromage/fromage.h first API sketch (labels-per-sample, callback query)
├── src/fromage.c             stubs returning -1
├── src/main.c                CLI that prints "fromage"
└── tests/test_fromage.c      one Criterion test (open/close)
```

### Where the proposal leads

The layout follows decisions E1, E2 and A7. Files appear only when their phase starts.

```text
fromage/
├── include/
│   └── fromage.h            the only public header (E1)
├── src/
│   ├── internal.h           internal types, fmg_ prototypes, limits
│   ├── compat.h             bit ops (clz/ctz), fsync flavour, endian helpers
│   ├── db.c                 open/close, options, error state, errmsg        P0–P1
│   ├── alloc.c              allocator hooks, checked wrappers               P1
│   ├── head.c               per-series samples, OOO, duplicates             P1
│   ├── query.c              cursors; later aggregation                      P1, P7
│   ├── strtab.c             string interning                                P2
│   ├── hashmap.c            open addressing                                 P2
│   ├── series.c             validation, canonical form, series table        P2
│   ├── vfs.c                VFS interface + POSIX                           P4
│   ├── vfs_mem.c            in-memory VFS (also used by tests)              P4
│   ├── crc32c.c, varint.c   checksums, LEB128, LE helpers                   P4
│   ├── wal.c                WAL write + replay                              P4
│   ├── bitstream.c          bit writer/reader                               P5
│   ├── chunk.c              Gorilla encode/decode                           P5
│   ├── pager.c              pages, header slots, freelist, cache            P6
│   ├── block.c              block directory, checkpoint                     P6
│   ├── postings.c           label → refs, matchers                          P7
│   ├── retention.c          time/size retention, limits                     P9
│   ├── sketch.c             DDSketch / exp. histogram                       P10
│   └── export.c             export cursor, Arrow C Data                     P11
├── cli/fromage_cli.c        insert / query / inspect / verify               P3
├── tests/
│   ├── unit/                test_<module>.c, one per module (Criterion)
│   ├── integration/         public-API-only tests, reopen cycles, model check
│   ├── system/              CLI scripts + golden outputs, run by ctest
│   ├── crash/               crash-point enumeration over vfs_mem
│   ├── support/             fault VFS, counting allocator, RNG, helpers
│   └── golden/              checked-in format files, read by tests at run time
├── fuzz/                    libFuzzer targets + corpus/ + dict files        P4+
├── bench/                   benchmark programs + scripts + results/         P3+
├── docs/
│   ├── FORMAT.md            byte-level WAL + main-file spec
│   ├── QUERY.md             exact semantics of aggregations
│   ├── CORRUPT.md           "how to corrupt fromage" (SQLite-style)
│   └── decisions/           0001-*.md ADRs
├── tools/amalgamate.*       P12
└── .github/workflows/ci.yml P0
```

**Two rules keep it clean:**
1. `include/fromage.h` never includes anything from `src/`.
2. No module reaches into another's structs. Modules talk through functions declared in `internal.h`.

---

## 6. Phases: read → decide → build → test

Every phase follows the same loop:
1. **Read** the listed material (time estimates included).
2. **Decide** the listed decisions and fill in their *Your call* lines.
3. **Build** in small steps, **tests first**.
4. **Done when** every exit check passes.
5. Then go to the next phase's *Read* step.

Don't read ahead more than one phase; it won't stick.

### Phase 0 — Foundations and decisions

**Read (≈ 3 h):**
- Prometheus *Data model* (10 min)
- Prometheus *Storage*: "On-disk layout", "Compaction", "Operational aspects" (20 min)
- Ganesh Vernekar Part 1, *The Head Block* (30 min)
- Reinartz, *Writing a TSDB from Scratch*: skim for the big picture (60 min; see the [reading list](#7-reading-list) for how to get it)
- SQLite *Appropriate Uses* (15 min)
- The C11 section of this handbook ([§8](#8-c11-and-c-features-what-to-use-and-how)) and Criterion's "Getting started" and "Assertions" pages (30 min)

**Decide:** P1–P5, M5, M6, A1, A2, A3, A6, A7, E1, E2, E3, E5, E8, E9, E10.

**Also read:** [§8.7 Idiomatic C](#87-idiomatic-c-for-this-project-if-youre-new-to-c) and [§13 Tooling](#13-tooling-the-bug-catching-toolbox) (45 min). They're the house rules for everything you write from Phase 1 on.

**Build:**
- [ ] Write ADRs (or fill the *Your call* lines) for the decisions above.
- [ ] Rewrite the public header to the v0.1 surface you decided: error enum, options struct, handles, `FROMAGE_NODISCARD` macro, `FROMAGE_API` macro. Keep it valid C99 and C++ (P6). Stub every function to return a "not implemented" error.
- [ ] `src/internal.h` with limits; the small helpers from [§8.3](#83-what-replaces-the-c23-features-you-would-have-used) (checked arithmetic, bit counting with a zero guard, `FMG_UNREACHABLE`), each with unit tests at its boundaries.
- [ ] CMake: put the Criterion tests behind a `FROMAGE_BUILD_TESTS` option, so the library configures and builds where Criterion isn't installed (E10).
- [ ] CMake: `-fvisibility=hidden`, a `FROMAGE_FUZZ` option, a `FROMAGE_COVERAGE` option, and a test directory structure.
- [ ] **Tooling setup ([§13](#13-tooling-the-bug-catching-toolbox)):**
  - the dev container (E10)
  - `CMakePresets.json` with the presets from §13.9
  - `.clang-tidy`
  - the full warning set, plus the gcc-only and clang-only warnings
  - clangd pointed at `compile_commands.json`
  - a pre-push script running format check, clang-tidy, a gcc `-fanalyzer` build and the tests
  
  Do this now, while the codebase is ten lines long and every warning is easy to fix.
- [ ] GitHub Actions per E5: glibc gcc and clang + sanitizers + analyzers, musl (Alpine), armv7 under QEMU.
- [ ] Test support: a deterministic RNG with a printed seed, overridable with `FROMAGE_TEST_SEED`.

**Test:** a version/strerror test, so CI is green from day one.

**Done when:** CI is green on all targets, and every Phase 0 decision has an answer.

### Phase 1 — One series in memory

**Read (≈ 1 h):** re-read your answers to W1, W2, R1 and R3. Read Criterion "Parameterized tests" and "Theories". Read SQLite *How SQLite Is Tested*, section on OOM testing (15 min).

**Decide:** W1 (in-memory part), W2, R1, R3, A4.

**Build:**
- [ ] `alloc.c`: allocator hooks plus a checked wrapper; handle `realloc(p, 0)` explicitly.
- [ ] `head.c`: a growable sorted array of `(ts, value)` for a single series. Out-of-order insert by binary search + `memmove`; duplicates overwrite.
- [ ] `query.c`: a cursor over `[from, to)`.
- [ ] `tests/support`: a **counting allocator** that fails on the Nth call.

**Test:**
- Insert then query.
- Empty database.
- Empty range; `from == to`; a range entirely before or after the data.
- Open-ended bounds.
- Out-of-order insert; duplicate overwrite.
- NaN, ±Inf and −0 round-trip **bit-exact** (compare as `uint64_t`, not as doubles).
- **OOM loop:** for N = 1, 2, …, fail the Nth allocation. Each time, check the call returns `FROMAGE_ENOMEM`, the database is still usable and ASan reports nothing. Stop when an N passes without failure.

**Done when:** all tests pass under ASan + UBSan, and the OOM loop is clean.

### Phase 2 — Labels become series

**Read (≈ 1.5 h):**
- Crafting Interpreters, *Hash Tables* (45 min)
- Prometheus `index.md`, *Symbol Table* and *Series* sections (20 min)
- Your M1–M4 notes

**Decide:** M1, M2, M3, M4, M9, W5, I1, I2.

**Build:**
- [ ] `strtab.c`: interning (string → id, id → string).
- [ ] `hashmap.c`: open addressing, 64-bit hash, full compare.
- [ ] `series.c`: validation, empty-value drop, sort, canonical encoding, lookup-or-create, cardinality cap.
- [ ] Make the head per-series.

**Test:**
- Same labels in a different order give the same ref; different labels give different refs.
- Empty value is the same as absent; duplicate name is rejected; invalid characters are rejected; length limits are enforced.
- The cardinality cap returns `EFULL`.
- **Forced hash collision:** a test-only hash that always returns 0 must still distinguish every series.
- Hash map growth across many resizes.
- OOM loop over `series_get`.

**Done when:** 100k random series can be created and found again, with tests green.

### Phase 3 — CLI demo and the first benchmark

**Read (≈ 45 min):** the hyperfine README (15 min) and [§9.5](#95-benchmarks) of this handbook.

**Decide:** the CLI input format: Prometheus text exposition, Influx line protocol, or CSV. Proposal: CSV-like `metric{labels} ts value` lines first.

**Build:**
- [ ] `cli/fromage_cli.c`: `insert` (from stdin) and `query metric{a="b"} --from --to`.
- [ ] `bench/bench_ingest.c`: in-memory ingest rate for batch sizes 1, 100 and 10k, over 1, 1k and 100k series.
- [ ] A synthetic data generator: constant, counter, random-walk gauge, jittered timestamps and late points.
- [ ] A README example that runs end to end.

**Test:** the first **system tests**: shell scripts in `tests/system/` that pipe input into the CLI and diff the output against golden files, registered with `add_test`.

**Done when:** the demo works and benchmark numbers are recorded in `bench/results/`.

### Phase 4 — Durability: VFS and WAL

**Read (≈ 5 h; the most important reading in the project):**
- SQLite *Atomic Commit* (45 min) and *Write-Ahead Logging* (30 min)
- Dan Luu, *Files are hard* (30 min)
- Pillai et al., *All File Systems Are Not Created Equal* (OSDI 2014), at least sections 1–3 and the findings (60 min)
- PostgreSQL wiki *Fsync Errors* (15 min)
- Apple `fsync(2)` and `fcntl(2)`, the `F_FULLFSYNC` part (10 min)
- Ganesh Vernekar Part 2, *WAL and Checkpoint* (30 min)
- Prometheus `wal.md` (15 min)
- SQLite *VFS* (20 min) and *How To Corrupt* (20 min)

**Decide:** D1, D3, D4, D5, D6, D10, W3, A5.

**Build:**
- [ ] **Write the WAL section of `docs/FORMAT.md` first.**
- [ ] `vfs.c` (POSIX), `vfs_mem.c` (in-memory, with "crash" support: discard everything not synced).
- [ ] `tests/support/vfs_fault.c`: fail, short-write or tear the Nth write; fail the Nth sync.
- [ ] `crc32c.c`, `varint.c`, little-endian helpers.
- [ ] `wal.c`: header with salt; `SERIES` and `SAMPLES` records; replay on open; stop at the first bad record.
- [ ] Directory fsync when the WAL is created.
- [ ] Poison the handle on a sync failure.

**Test:**
- Insert → close → reopen → query.
- **Torn tail:** truncate the WAL at *every* byte offset of the last record, then reopen. All earlier batches must be present and the torn one absent.
- **Garbage tail:** correct length, zeroed or garbage payload.
- Corrupted middle record: replay stops there, and every batch before it is present.
- Stale records from before a reset are not replayed (the salt test).
- **Crash enumeration** (see [§9.4](#94-crash-and-fault-testing)): for each write and sync position N in a scripted workload, crash at N, then reopen. The state must equal a prefix of the committed batches, and with `FULL` sync must include every acknowledged batch.
- Sync failure: every later call returns `EIO`.

**Fuzz:** the first target, WAL replay over arbitrary bytes. It must never crash or leak (see [§9.6](#96-fuzzing)).

**Done when:** crash enumeration passes for every N, and the fuzzer has run for at least 30 minutes with no findings.

### Phase 5 — Gorilla chunks

**Read (≈ 2 h):**
- Gorilla paper §4.1 (45 min). §2–3 are optional context.
- Prometheus `chunks.md`, the XOR chunk part (15 min)
- Chimp paper, §1–3, to know the alternative (45 min, optional)

**Decide:** C1, C2, C3, M8.

**Build:**
- [ ] `bitstream.c`: write and read N bits (1 ≤ N ≤ 64) and single bits.
- [ ] `chunk.c`: delta-of-delta timestamps, XOR values, the cut rule, and an encoding byte.
- [ ] The head stores sealed chunks plus one open chunk per series.

**Test:**
- Bitstream: every width 1–64, at every bit offset 0–7; reading past the end fails cleanly.
- Chunk round trip:
  - property tests on random data with a printed seed
  - constant series
  - a counter
  - huge time gaps (escape bucket)
  - negative timestamps
  - negative deltas (late points shouldn't reach a chunk, but the decoder must not crash)
  - a single-sample chunk
  - NaN, ±Inf and −0 bit-exact
  - every leading/trailing-zero edge: XOR with 0, 31, 32 and 63 leading zeros, a 64-bit meaningful length
- A **golden file:** a checked-in encoded chunk, read from `tests/golden/`, must decode to known values. If the format changes, the test fails on purpose.

**Fuzz:**
- A decoder on random bytes: never crash.
- A **round-trip fuzzer:** bytes → samples → encode → decode → must be equal.

**Benchmark:** bytes per sample on each synthetic dataset, and encode and decode speed. Compare with Gorilla's 1.37 bytes/point.

**Done when:** the round trip is exact, the fuzzers are clean, and the numbers are recorded.

### Phase 6 — Main file: pager and checkpoint

**Read (≈ 5 h):**
- Howard Chu, *MDB: A Memory-Mapped Database…* (LMDB paper): meta pages, copy-on-write, free pages (60 min)
- SQLite *Database File Format*, §1 header and §4 WAL (45 min)
- Ganesh Vernekar Part 3 (head chunks on disk) and Part 4 (block and index) (60 min)
- *Database Internals* (Petrov): chapters on file formats, and on transaction processing and recovery (2 h, optional; see the reading list note)

**Decide:** D2, D7, D8, D9, D11, D12, I4, M7.

**Build:**
- [ ] **Write the main-file section of `docs/FORMAT.md` first.**
- [ ] `pager.c`: page I/O through the VFS, per-page CRC, two header slots, freelist with a "freed at checkpoint N" tag, fixed-size page cache.
- [ ] `block.c`: block directory and the checkpoint procedure from [§4.4](#44-checkpoint-crash-safe-ordering).
- [ ] Open = choose the valid header, then replay the WAL after it.
- [ ] Exclusive file lock; refuse fds 0–2.
- [ ] CLI `inspect` (dump headers and stats) and `verify` (check every page CRC and structural invariant). `verify` becomes the integrity check used by every crash test.

**Test:**
- **Crash enumeration across checkpoint:** crash after each write and sync of the checkpoint, reopen, `verify`, and the state equals before or after.
- Corrupt header A (bad CRC): open uses B. Corrupt both: `ECORRUPT`.
- Torn header write mid-sector.
- A page freed at checkpoint N is never reused before N+1 commits (assert on it).
- Full disk (fault VFS returns `ENOSPC`): `FROMAGE_EFULL`, and the database is still consistent.
- Golden main-file fixture.

**Fuzz:** open arbitrary bytes as a main file. It must return `ECORRUPT` or succeed, and never crash.

**Done when:** a scripted 1M-point workload with random crashes always reopens consistent.

### Phase 7 — Real queries

**Read (≈ 1.5 h):** Ganesh Vernekar Part 5, *Queries* (45 min); Prometheus `index.md`, *Postings* sections (15 min).

**Decide:** R2, R4, R5, R6, I3.

**Build:**
- [ ] `postings.c`: label pair → sorted refs, rebuilt at open; intersect, union and subtract.
- [ ] A query API with matchers, `[from, to)`, and optional `step` + aggregation.
- [ ] Aggregations: count, sum, min, max, avg, last, rate, increase.
- [ ] CLI flags for aggregation.
- [ ] `docs/QUERY.md` with exact formulas.

**Test:**
- **Model-based testing:** run random writes and queries against fromage *and* a trivially simple reference model (a flat array of every point), and compare.
- Negative-timestamp bucket alignment.
- Counter reset.
- A `!=`-only query is rejected.
- A snapshot cursor doesn't see writes made after its creation.

**Benchmark:** query latency for 1, 10, 100 and 1000 series × 1 h, 1 d and 30 d ranges.

### Phase 8 — Late data and compaction on disk

**Read (≈ 1.5 h):**
- Grafana's *Introducing out-of-order sample ingestion* (Mimir, 2022) (30 min)
- Ganesh Vernekar Part 6, *Compaction and Retention* (45 min)

**Decide:** W1 (on-disk part).

**Build:**
- [ ] Per-series out-of-order chunks; `ooo_window`.
- [ ] Overlapping chunks merged at query time.
- [ ] Compaction: rewrite overlapping chunks into clean ones during checkpoint, or on demand.

**Test:**
- Late points across a checkpoint boundary.
- An offline-device scenario: 6 hours of backfill.
- A point outside the window is rejected and counted.
- Model-based test again, with late data.
- Crash enumeration during compaction.

### Phase 9 — Bounded storage

**Read (≈ 30 min):** re-read Prometheus *Storage*, "Operational aspects" (retention by time and size), and Ganesh Part 6, retention section.

**Decide:** S1, S2, S3, S4, W4.

**Build:**
- [ ] Retention by age (whole blocks).
- [ ] Retention by size, plus truncation of trailing free pages.
- [ ] `memory_limit` → early checkpoint → `EFULL`.
- [ ] `fromage_stats`.

**Test:**
- Write forever under a 10 MB limit: the file never exceeds the limit plus slack, and the newest data is always present.
- Clock-skew scenario.
- `EFULL` behaviour.

### Phase 10 — Sketch rollups (the differentiator)

**Read (≈ 3 h):**
- DDSketch paper, §1–3 (90 min)
- Prometheus *Native Histograms* spec: schema, buckets, zero bucket (45 min)
- OTel data model, *ExponentialHistogram* (30 min)
- t-digest paper, introduction and merging, optional (45 min)

**Decide:** S5, S6, M6 (sketch value type).

**Build:**
- [ ] `sketch.c`: bucket index, insert, merge, quantile, collapse, zero bucket, negatives.
- [ ] A rollup tier config; rollup buckets computed at checkpoint.
- [ ] Quantile aggregation over raw data and over rollups.

**Test:**
- p50, p95 and p99 from rollups are within α (relative) of exact quantiles over raw data, across distributions: uniform, log-normal, Pareto, bimodal.
- Merge is associative and commutative (property test).
- Golden sketch encoding.
- Fuzz the sketch decoder.

### Phase 11 — Interop and export

**Read (≈ 1.5 h):** Arrow *C Data Interface* (45 min) and *C Stream Interface* (20 min); Arrow *Columnar format*, primitive layout and validity bitmaps (20 min).

**Decide:** A8.

**Build:**
- [ ] `fromage_export_since(seq)` with acknowledgement.
- [ ] An Arrow C Data/Stream export of query results: a struct array `+s` with children `tsn:UTC` "ts" and `g` "value"; buffers 64-byte aligned; release callbacks.

**Test:**
- The export resumes exactly where the acknowledgement left off, across crashes.
- An Arrow round trip through pyarrow in a system test.

### Phase 12 — Release hardening

**Read (≈ 1 h):** SQLite *Amalgamation* and *How SQLite Is Tested* (all of it, this time).

**Decide:** E6, E7, P3 (final), D11 (freeze the format).

**Build:**
- [ ] The amalgamation build.
- [ ] Python binding.
- [ ] `docs/CORRUPT.md`, an "appropriate uses" page, and the format spec frozen at version 1.
- [ ] A release checklist.

**Test:**
- The amalgamation passes the full test suite.
- The size target from P4 is enforced in CI.
- Coverage report reviewed, aiming for full branch coverage on decoders and recovery.

---

## 7. Reading list

**Status column:**
- ✓ read for this handbook
- ⚠ couldn't be fetched; the note says why
- ○ not read (a book, or optional)

### Time-series database design

| Phase | Source | Status | What you get |
|---|---|---|---|
| 0 | **Prometheus, "Data model"**: https://prometheus.io/docs/concepts/data_model/ | ✓ | series identity, label rules, empty = absent, `__name__` |
| 0, 9 | **Prometheus, "Storage"**: https://prometheus.io/docs/prometheus/latest/storage/ | ✓ | 2 h blocks, 128 MB WAL segments, 1–2 bytes/sample, retention rules |
| 0 | **Fabian Reinartz, "Writing a Time Series Database from Scratch"** (2017), originally https://fabxc.org/tsdb/ | ⚠ that domain no longer resolves, and no mirror was found. Open the snapshot on web.archive.org in a browser. Partial secondary source: Oren Eini, "re: Writing a time series database from Scratch" (2017), https://ayende.net/Blog/177954/re-writing-a-time-series-database-from-scratch | why TSDBs have a head, chunks, blocks and an inverted index |
| 0 | **Ganesh Vernekar, "Prometheus TSDB" Part 1: The Head Block**: https://ganeshvernekar.com/blog/prometheus-tsdb-the-head-block/ | ✓ | the 120-sample / time-range cut rule; head lifecycle |
| 4 | Part 2: WAL and Checkpoint: https://ganeshvernekar.com/blog/prometheus-tsdb-wal-and-checkpoint/ | ✓ | logical WAL records, ordering, checkpointing |
| 6 | Part 3: Mmapping Head Chunks: https://ganeshvernekar.com/blog/prometheus-tsdb-mmapping-head-chunks-from-disk/ | ✓ | flushing head chunks with series ref + min/max ts |
| 6 | Part 4: Persistent Block and its Index: https://ganeshvernekar.com/blog/prometheus-tsdb-persistent-block-and-its-index/ | ✓ | symbol table, series, postings, TOC |
| 7 | Part 5: Queries: https://ganeshvernekar.com/blog/prometheus-tsdb-queries/ | ✓ | matchers, postings intersection and subtraction, lazy iteration |
| 8, 9 | Part 6: Compaction and Retention: https://ganeshvernekar.com/blog/prometheus-tsdb-compaction-and-retention/ | ✓ | ×3 compaction ranges, whole-block retention |
| later | Part 7: Snapshot on Shutdown: https://ganeshvernekar.com/blog/prometheus-tsdb-snapshot-on-shutdown/ | ✓ | faster restart; probably unnecessary if you checkpoint often |
| 4–7 | **Prometheus TSDB format docs**: https://github.com/prometheus/prometheus/tree/main/tsdb/docs/format (`wal.md`, `chunks.md`, `index.md`, `head_chunks.md`, `tombstones.md`) | ✓ | real byte layouts to compare yours against |
| 8 | **Jesús Vázquez & Ganesh Vernekar, "New in Grafana Mimir: Introducing out-of-order sample ingestion"** (2022): https://grafana.com/blog/2022/09/07/new-in-grafana-mimir-introducing-out-of-order-sample-ingestion/ | ✓ | out-of-order window, 30-sample out-of-order chunks, write-behind log, overlapping blocks |

### Compression

| Phase | Source | Status | What you get |
|---|---|---|---|
| 5 | **Pelkonen et al., "Gorilla: A Fast, Scalable, In-Memory Time Series Database"** (VLDB 2015): https://www.vldb.org/pvldb/vol8/p1816-teller.pdf. §4.1 is essential | ✓ | delta-of-delta buckets, XOR float encoding, 1.37 B/point |
| 5 (optional) | **Liakos et al., "Chimp: Efficient Lossless Floating Point Compression for Time Series Databases"** (VLDB 2022): https://www.vldb.org/pvldb/vol15/p3058-liakos.pdf; code: https://github.com/panagiotisl/chimp | ✓ | improved XOR coding: Chimp about 10% and Chimp128 about 40% smaller than Gorilla on their data |
| 5 (optional) | Aliaksandr Valialkin, "VictoriaMetrics: achieving better compression for time series data than Gorilla" (Medium/faun.pub) | ⚠ blocked (HTTP 403); open in a browser | decimal-integer conversion instead of XOR |

### Durability, storage engines and SQLite

| Phase | Source | Status | What you get |
|---|---|---|---|
| 0 | **SQLite, "Appropriate Uses"**: https://www.sqlite.org/whentouse.html | ✓ | how to position a library honestly |
| 4 | **SQLite, "Atomic Commit"**: https://www.sqlite.org/atomiccommit.html | ✓ | written-down storage assumptions; a single commit point; crash-test VFS |
| 4 | **SQLite, "Write-Ahead Logging"**: https://www.sqlite.org/wal.html | ✓ | checkpoints, starvation, sync levels |
| 4, 12 | **SQLite, "How To Corrupt An SQLite Database File"**: https://www.sqlite.org/howtocorrupt.html | ✓ | real-world failure modes: fd reuse, POSIX locks, fork, lying disks |
| 4 | **SQLite, "The OS Interface or VFS"**: https://www.sqlite.org/vfs.html | ✓ | VFS shape, test shims |
| 6 | **SQLite, "Database File Format"**: https://www.sqlite.org/fileformat2.html | ✓ | how to write a format spec; WAL salts and checksums |
| 1, 12 | **SQLite, "How SQLite Is Tested"**: https://www.sqlite.org/testing.html | ✓ | OOM / I/O-error / crash loops, fuzzing, coverage |
| 12 | **SQLite, "The Amalgamation"**: https://www.sqlite.org/amalgamation.html | ✓ | single-file distribution |
| 4 | **Dan Luu, "Files are hard"**: https://danluu.com/file-consistency/ | ✓ | reordering, size-before-data appends, directory fsync, rename isn't crash-atomic |
| 4 | **Pillai et al., "All File Systems Are Not Created Equal"** (OSDI 2014): https://www.usenix.org/system/files/conference/osdi14/osdi14-paper-pillai.pdf | ✓ | which file systems break which atomicity and ordering assumptions; the ALICE method; 60 bugs in 11 real applications |
| 4 | **PostgreSQL wiki, "Fsync Errors"**: https://wiki.postgresql.org/wiki/Fsync_Errors | ✓ | never retry fsync |
| 4 | Apple `fsync(2)` / `fcntl(2)` man pages (`man 2 fsync`, `man 2 fcntl` on your Mac) | ✓ | `F_FULLFSYNC` and why |
| 6 | **Howard Chu, "MDB: A Memory-Mapped Database and Backend for OpenLDAP"**: https://www.openldap.org/pub/hyc/mdm-paper.pdf | ✓ | two meta pages, copy-on-write, free-page reuse keyed by transaction ID |
| 6 (optional) | **Alex Petrov, *Database Internals*** (O'Reilly, 2019), Part I | ○ a paid book, not read for this handbook. Use its table of contents to find the chapters on file formats, page structure, and transaction processing and recovery | pages, freelists, page caches, recovery |
| 4 (optional) | Rebello et al., "Can Applications Recover from fsync Failures?" (USENIX ATC 2020): https://www.usenix.org/system/files/atc20-rebello.pdf | ○ | deeper on fsync failure |

### Sketches and interop

| Phase | Source | Status | What you get |
|---|---|---|---|
| 10 | **Masson, Rim, Lee, "DDSketch"** (VLDB 2019): https://arxiv.org/abs/1908.10693 | ✓ | log buckets, relative-error guarantee, merge by addition, collapsing |
| 10 | **Prometheus, "Native Histograms" spec**: https://prometheus.io/docs/specs/native_histograms/ | ✓ | base-2^(2^−n) schema, spans, zero bucket |
| 10 | **OpenTelemetry metrics data model, ExponentialHistogram**: https://opentelemetry.io/docs/specs/otel/metrics/data-model/#exponentialhistogram | ✓ | the same buckets, index off by one from Prometheus, perfect subsetting |
| 10 (optional) | **Dunning & Ertl, "Computing Extremely Accurate Quantiles Using t-Digests"**: https://arxiv.org/abs/1902.04023 | ✓ | the main alternative: very accurate at the tails, weaker merge guarantees |
| 11 | **Apache Arrow, C Data Interface**: https://arrow.apache.org/docs/format/CDataInterface.html | ✓ | `ArrowSchema` / `ArrowArray` and the ownership rules |
| 11 | **Apache Arrow, C Stream Interface**: https://arrow.apache.org/docs/format/CStreamInterface.html | ✓ | streaming batches; end of stream = released struct |

### C, tooling and testing

| Phase | Source | Status | What you get |
|---|---|---|---|
| 0 | **cppreference, C language reference** (https://en.cppreference.com/w/c), especially its C11 pages | ○ (its C23 page was read for the earlier C23 plan) | what C11 provides; when behaviour is undefined |
| 0–1 | **Criterion docs**: https://criterion.readthedocs.io/en/master/: "Getting started", "Assertions", "Parameterized tests", "Theories", "Environment and CLI" | ✓ | everything in [§9.1](#91-unit-tests-with-criterion) |
| 4 | **libFuzzer**: https://llvm.org/docs/LibFuzzer.html | ✓ | fuzz targets, corpus, flags |
| 2 | **Robert Nystrom, *Crafting Interpreters*, "Hash Tables"**: https://craftinginterpreters.com/hash-tables.html | ✓ | open addressing, load factor, tombstones, FNV-1a, interning |
| 3 | **hyperfine**: https://github.com/sharkdp/hyperfine | ✓ | CLI benchmarking |
| anytime | **Jens Gustedt, *Modern C*** (free PDF, editions covering C23) | ○ | a reference, not cover-to-cover |
| 5 (optional) | Google, "Structure-aware fuzzing": https://github.com/google/fuzzing/blob/master/docs/structure-aware-fuzzing.md | ○ | smarter fuzzers for structured formats |

---

## 8. C11 and C features: what to use and how

### 8.1 Principles

- **Bytes on disk are not structs.** Encode and decode every field explicitly.
- **Every number from a file is hostile** until it is range-checked and overflow-checked.
- **Undefined behaviour is a bug even when the tests pass.** UBSan is on in Debug for that reason.
- **Small, boring, explicit** beats clever. You'll read this code at 2 a.m. while debugging a crash test.
- **Portable C11 plus POSIX, nothing else.** No GNU-only syntax in the library, except a few compiler builtins wrapped in one internal header, each with a portable fallback.

### 8.2 Why C11, and what was verified

The decision and the comparison table are in [P6](#p6--language-standard-and-minimum-compiler). What was tested in November 2026 *(verified)*:

| Environment | Result |
|---|---|
| gcc 4.9.4, 5.5, 7.5, 9.5 (Docker, `gcc:<version>` images, x86-64 emulated) | a C11 feature program compiles cleanly with `-std=c11 -Wall -Wextra -Wpedantic`. fromage's sources compile cleanly with gcc 4.9 |
| gcc 15.2 / clang 21 (Ubuntu 26.04), gcc 16.2 / clang 23 (Fedora 45), gcc 15.2 on musl (Alpine; aarch64 and armv7) | modern compilers, all fine with C11 |
| Apple clang 21 (the Mac, until the Linux laptop arrives) | fromage builds and passes its tests with `-std=c11` |

**C11 features you get** (all verified on gcc 4.9 unless noted):

| Feature | Use it for |
|---|---|
| `_Static_assert(expr, "msg")`, or `static_assert` via `<assert.h>` (**the message is required** in C11) | sizes and constant relationships the format depends on |
| `alignas` / `alignof` (`<stdalign.h>`) | 64-byte-aligned Arrow export buffers |
| anonymous structs and unions | tagged variants in internal structs |
| `_Generic` | rarely; plain named functions are clearer |
| `<stdatomic.h>` (optional in C11: check `__STDC_NO_ATOMICS__`) | later, for the single-writer/many-reader design (A6) |
| `<stdbool.h>`, `<stdint.h>`, `<inttypes.h>` | `bool`, fixed-width integers, `PRId64` |
| `aligned_alloc` | aligned buffers *(not tested here)* |

**C11 features to avoid:**
- **VLAs:** optional in C11, and unbounded stack use (`-Wvla`).
- **`<threads.h>`:** optional, and not universally available; use pthreads if you need threads.
- **Annex K "bounds-checked" functions** (`memcpy_s` …): optional, and not implemented by glibc or musl.

**Gotchas from C11 itself:**
- `f()` declares a function with *unspecified* parameters, not none. Always write `f(void)`; `-Wstrict-prototypes` catches it.
- `realloc(p, 0)` has implementation-defined behaviour (C23 made it undefined), so your allocator wrapper handles size 0 itself.
- Signed overflow is undefined behaviour. That's what the checked-arithmetic helpers in §8.3 are for.
- **Enum constants are `int`.** An enum can't hold a 64-bit constant; use `#define` or a `static const uint64_t` for those.

### 8.3 What replaces the C23 features you would have used

Each row is a small, portable replacement. Most of them live in one internal header (`src/internal.h` or `src/compat.h`).

| C23 feature | C11 replacement | Notes |
|---|---|---|
| `ckd_add` / `ckd_mul` (checked arithmetic) | **your own small helpers**: add/sub/mul for `uint64_t`, `int64_t` and `size_t`, returning `bool` overflow | Unsigned: `a > MAX - b` before adding. Signed: check the signs first. You may use `__builtin_add_overflow` etc. inside them *when available* (gcc ≥ 5, verified; any modern clang), with the portable check as fallback, because gcc 4.9 lacks it (verified). Test every helper at the boundaries |
| `[[nodiscard]]` | a `FROMAGE_NODISCARD` macro → `__attribute__((warn_unused_result))` on gcc/clang, empty elsewhere | **Gotcha (verified on gcc 4.9 → 9):** gcc warns even when the call is cast to `(void)`. Put it only on functions where ignoring the result is always a bug. For a rare deliberate ignore, assign the result to a variable and mark *that* unused |
| `constexpr` | `enum { FMG_PAGE_SIZE = 4096 };` for int-sized constants; `#define` for 64-bit ones | `static const` objects are **not** constant expressions in C (they can't size an array or be a `case` label) |
| `nullptr` | `NULL` | |
| `bool` keyword | `<stdbool.h>` | |
| `typeof` | avoid; write plain functions | `__typeof__` exists as an extension, but keep the library portable |
| `enum : uint8_t` | plain `enum` in memory; encode it to disk as an explicit `uint8_t` | add a `_Static_assert` that the largest value fits in 8 bits |
| binary literals `0b…` | hex (`0x…`) with a comment showing the bits | `0b` is an extension before C23: `-Wpedantic` warns on both clang and gcc *(verified)* |
| digit separators | none; write `1000000` | |
| `#embed` (golden files) | tests **read golden files at run time** from `tests/golden/`, with the path passed in by CMake as a compile definition | simpler than generating C arrays; keeps fixtures as plain files |
| `= {}` | `= {0}` | the universal zero initialiser in C |
| `unreachable()` | an `FMG_UNREACHABLE()` macro → `__builtin_unreachable()` on gcc/clang. In Debug, make it `assert(0)` so mistakes are caught | |
| `<stdbit.h>` bit counting | `__builtin_clzll` / `__builtin_ctzll` / `__builtin_popcountll` (verified on gcc 4.9) behind small `fmg_clz64`-style helpers | **The builtins are undefined for 0**, and a Gorilla XOR is 0 whenever a value repeats. The helper must check for 0 and return 64. Test that case explicitly |
| `strdup` / `strndup` | POSIX versions (visible thanks to `_POSIX_C_SOURCE`) | the library allocates through its own hooks anyway |
| `printf("%b")` | a small bit-dump helper for debugging bitstreams | |
| `timespec_getres` | POSIX `clock_getres` | |

### 8.4 Classic C techniques this project needs

| Technique | Where | How / watch out for |
|---|---|---|
| Fixed-width ints (`<stdint.h>`), `PRId64` etc. (`<inttypes.h>`) | everywhere | `int64_t` timestamps, `uint64_t` file offsets, `size_t` in-memory sizes, `uint32_t` series refs. Never `long`: it's 32 bits on 32-bit Linux and on Windows |
| Opaque types | public API | declare `typedef struct fromage_db fromage_db;` in the header, define the struct only in `src/` |
| `static` functions, `static inline` helpers | every module | everything not in `internal.h` is `static`. Small encode/decode helpers are `static inline` in a header |
| Designated initializers | options, test tables | `(fromage_options){ .size = sizeof(fromage_options), .sync_mode = … }`. Unnamed fields become zero |
| Compound literals | tests, small arrays | pass label arrays inline in tests |
| Flexible array members | variable-size internal structs (a chunk buffer) | one allocation for header + data |
| `memcpy` for type punning | float ↔ bits (Gorilla XOR), unaligned loads | `memcpy(&bits, &value, 8)` is the defined way; compilers turn it into one instruction. **Never** `*(uint64_t *)&value` (strict-aliasing UB) |
| Explicit little-endian encode/decode | WAL, pages, chunks | byte shifts or `memcpy` + byte swap. Test on big-endian later via QEMU |
| **Shift rules** | the bitstream | shifting a 64-bit value by 64 or more is **undefined** (UBSan catches it). A Gorilla writer that handles "64 meaningful bits" must special-case it. Do bit-twiddling on unsigned types only |
| Bit counting: `__builtin_clzll` / `__builtin_ctzll` behind `fmg_clz64`-style helpers | XOR leading/trailing zeros | the builtins are **undefined for 0**, and the XOR is 0 whenever a value repeats, so the helper checks for 0 and returns 64 |
| `goto cleanup` | functions that acquire several resources | the one acceptable `goto`: a single exit path that frees in reverse order. Pairs well with OOM tests |
| `const` correctness | APIs and internal helpers | `const` on every pointer parameter the function doesn't modify |
| `restrict` | the hot encode/decode loops, only if a benchmark shows it helps | a promise that pointers don't alias; breaking it is UB |
| `_Generic` | maybe a type-generic put/get helper | optional; plain named functions are clearer |
| `alignas` / `alignof` | Arrow export buffers | Arrow recommends 64-byte alignment. Use `aligned_alloc` through your allocator, or over-allocate |
| `assert` | internal invariants only | never for input validation, because asserts vanish in Release. Consider SQLite-style `ALWAYS(x)` / `NEVER(x)` macros: assert in Debug, plain in Release |
| Locale-free character checks | label validation | compare byte ranges (`c >= 'a' && c <= 'z'`), not `isalpha()`, which depends on the locale |
| Avoid VLAs | everywhere | unbounded stack use from input-controlled sizes. `-Wvla` will flag them |

### 8.5 POSIX and OS APIs you'll use

| API | Phase | Notes |
|---|---|---|
| `open(…, O_CLOEXEC)`, `close` | 4 | refuse fds 0–2 (SQLite lesson) |
| `pread` / `pwrite` | 4, 6 | positional I/O: no shared file offset, and no `lseek`. Handle short reads and writes in a loop, and `EINTR` |
| `fdatasync` / `fsync` | 4 | `fdatasync` for data files, and **fsync the directory** after creating or renaming files (open the directory read-only, then `fsync`) |
| `ftruncate` | 4, 9 | WAL reset, shrinking the main file |
| `flock` (or OFD `fcntl` locks on Linux) | 6 | exclusive open; avoid classic POSIX `fcntl` locks (released by any `close`) |
| `clock_gettime(CLOCK_MONOTONIC)` | 3+ | benchmarks and the `NORMAL` sync timer. **Never** use it for sample timestamps |
| `getentropy` | 4 | WAL salts |

### 8.6 Compiler and build flags

Warning, hardening and sanitizer flags are covered in [§13](#13-tooling-the-bug-catching-toolbox). The build-shape flags:

| Flag | Why |
|---|---|
| `-std=c11` + `-D_POSIX_C_SOURCE=200809L` (via CMake) | already set |
| `-fvisibility=hidden` | export only `FROMAGE_API` symbols (A7) |
| `-fsanitize=fuzzer` (clang on Linux, or Homebrew clang on macOS) | fuzz targets. Library objects use `-fsanitize=fuzzer-no-link` |
| `-DFUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION` | in fuzz builds, lets you bypass CRC checks so the fuzzer reaches the decoders behind them (libFuzzer docs) |
| `-fprofile-instr-generate -fcoverage-mapping` | coverage with `llvm-cov` |
| `-O2 -g`, no sanitizers | benchmarks |

### 8.7 Idiomatic C for this project (if you're new to C)

C gives you no safety net, so idiomatic C is mostly *conventions that make bugs impossible or obvious*. Learn these before Phase 1, and treat them as house rules. Each rule names the bug class it prevents. Each is a proposal, so adopt or adjust.

#### Ownership: who frees what

Almost every use-after-free, double free and leak is an ownership confusion.

- **Every allocation has exactly one owner at any moment.** Write the owner down in the comment of every function that takes or returns a pointer: "borrows", "takes ownership" or "returns owned; free with X".
- **Create/destroy pairs.** Every `fmg_x_new` / `fmg_x_init` has exactly one `fmg_x_free` / `fmg_x_fini`. Write the free function in the same sitting as the create function.
- **`const T *` means borrowed and read-only.** A non-const pointer parameter means the function may modify the data, but still doesn't own it unless the comment says so.
- **Two allocation styles**, and the API comment says which:
  - The caller passes a struct, the library fills it. No allocation, no ownership question.
  - The library returns an owned handle. The caller frees it with the matching `_free`.
- **Never keep a pointer into a growable array across an append.** `realloc` may move the whole array, so the old pointer becomes dangling. This is *the* classic use-after-free in container code. Store indices, not pointers, for anything that lives in a dynamic array (e.g. series refs, not `series *`).
- **Arenas for "many small things that die together"**, e.g. scratch memory for one query. Allocate from a bump arena, free the whole arena at the end. There are no individual frees, so no double frees or leaks inside it.

#### Errors and cleanup

- **One error convention everywhere** (decision A1). Return an `int` code, and return results through out-parameters.
- **Initialise every pointer to `NULL`** at the top of a function, so the cleanup path can free unconditionally. `free(NULL)` is a no-op.
- **`goto cleanup` (single exit)** in functions that acquire more than one resource. On failure, jump to the label that frees what was acquired, in reverse order. This is the one idiomatic use of `goto` in C, and the Linux kernel and SQLite both do it.
- **Check every return value.** `FROMAGE_NODISCARD` (`warn_unused_result`) and `-Werror` make the compiler enforce this.
- **Never leave an out-parameter half-written on error.** Write it only on success, or document what it contains on failure.

#### Bounds: pointer + length, always

Buffer overflows come from a pointer travelling without its length.

- **Pass `(pointer, length)` together**, or wrap them in a small struct (a "slice": a byte pointer and a size).
- **Parse with a reader cursor:** a struct holding `pos` and `end`. Every read function first checks `end - pos >= needed` and returns `FROMAGE_ECORRUPT` otherwise. All WAL, page and chunk decoding goes through it. This one pattern prevents most overflow bugs in decoders.
- **Lengths are `size_t`.** Subtract sizes only after checking the order: `len - 1` when `len == 0` wraps to a huge number.
- **Never trust a NUL terminator from disk or the network.** Strings from files are (pointer, length).
- **Banned functions:** `strcpy`, `strcat`, `sprintf`, `gets`, `strtok`, `atoi`, `alloca`. Use `memcpy` with known lengths, `snprintf`, and `strtol`/`strtoll` with error checks. clang-tidy can enforce the ban.

#### Integers: where C bites hardest

- **Signed overflow is undefined behaviour**, and the optimiser assumes it never happens. Use the checked-arithmetic helpers ([§8.3](#83-what-replaces-the-c23-features-you-would-have-used)) for anything derived from input.
- **Integer promotion:** a `uint8_t` shifted left is first converted to `int`. So `b << 24` with the top bit set overflows an `int`: UB. Cast to `uint32_t` or `uint64_t` *before* shifting.
- **Shifting by ≥ the type width is UB** (`x << 64`). It shows up in every bitstream writer.
- **Comparing signed with unsigned** converts the signed value to unsigned (`-1 > 0u` is true). `-Wsign-compare` (part of `-Wextra`) catches it; never silence it with a cast without thinking.
- **`double` → integer conversion of an out-of-range value is UB.** Relevant to aggregations that turn doubles into timestamps or counts: range-check first.
- **`%` and `/` truncate toward zero for negatives.** Bucket alignment for negative timestamps needs a floor division helper (decision R2).

#### Initialisation and lifetime

- **Always initialise.** `T x = {0};` for structs, explicit values for scalars. Reading uninitialised memory is UB and the classic "works in Debug, breaks in Release" bug. MSan and Valgrind find it ([§13](#13-tooling-the-bug-catching-toolbox)).
- **Never return a pointer to a local variable**, and never keep a pointer to a stack buffer after its function returns.
- **After `free(p)`, either `p` goes out of scope immediately or you set `p = NULL`.** Dangling pointers that stay in long-lived structs are how use-after-free bugs survive code review.

#### Headers, modules and naming

- Every `.c` file has a matching `.h` (or entries in `internal.h`) declaring only what other modules need. Everything else is `static`.
- **Header guards**: `#ifndef FROMAGE_X_H`. `#pragma once` works everywhere you care about but isn't standard C.
- **Include what you use:** each file includes the headers for the symbols it uses, never relying on another header to include them for it.
- **Naming:** `fromage_` for public symbols, `fmg_<module>_<verb>` for internal ones (`fmg_wal_append`, `fmg_chunk_decode`), `UPPER_CASE` for macros and constants.
- **Units in names** where it matters: `ts_ns`, `size_bytes`, `timeout_ms`. A timestamp in the wrong unit is a silent bug.

#### Macros

- Prefer `static inline` functions. They're type-checked, debuggable, and never evaluate an argument twice.
- When you need a macro, parenthesise every parameter and the whole expansion, and wrap statement macros in `do { … } while (0)`.
- Keep macros for the things only macros can do: `FROMAGE_API`, the `ALWAYS`/`NEVER` testing macros, and the `compat.h` shims.

#### `assert` vs error handling

- `assert` checks **your** invariants: things that are impossible if the code is correct. They vanish in Release builds.
- Bad input, bad files and out-of-memory are **not** invariant violations. They're error returns, every time.
- Assert liberally on invariants. In Debug, a failed assert is a free bug report that points at the exact line.

#### How to learn the rest quickly

- **cppreference.com (C section)** for every library function: it documents exactly when behaviour is undefined.
- **Compiler Explorer (godbolt.org):** paste a function and see what it compiles to, or what UBSan inserts. It's the fastest way to understand a surprising optimisation.
- **Let the tools teach you:** each warning and sanitizer report links to a rule. Read the explanation instead of silencing it.
- ***Modern C*** (Gustedt) for the language in depth, and SQLite's source as an example of disciplined C in a storage engine.

---

## 9. Testing strategy

The SQLite bar, for scale: about 590 times more test code than library code. It has four independent harnesses, OOM / I/O-error / crash loops, 100% branch coverage, and fuzzing that now takes most of its test CPU time (*How SQLite Is Tested*). You don't need TH3 or MC/DC. You **do** need the loops and the fuzzing, because they find the bugs that matter in a storage engine.

### Test levels at a glance

| Level | What it proves | Where | Runs |
|---|---|---|---|
| Unit | one module in isolation | `tests/unit/` | every build |
| Property / round-trip | invariants over random inputs (printed seed) | `tests/unit/` | every build (small N), CI (large N) |
| Golden-file | the on-disk format hasn't changed by accident | `tests/golden/`, read at run time | every build |
| OOM loop | every allocation failure is handled | `tests/unit/`, `tests/integration/` | every build |
| Integration | modules together, through the public API only; close/reopen cycles | `tests/integration/` | every build |
| Model-based | fromage agrees with a trivial reference implementation | `tests/integration/` | CI (longer runs nightly) |
| Crash / fault | any crash point leaves a valid, expected state; I/O errors are handled | `tests/crash/` | CI |
| Corruption | damaged files give `ECORRUPT`, never a crash | `tests/crash/` + fuzzers | CI |
| System / end-to-end | the CLI and the real POSIX VFS on a real filesystem | `tests/system/` (shell + golden output) | CI |
| Fuzzing | decoders survive arbitrary bytes | `fuzz/` | locally for hours; CI replays the corpus |
| Benchmarks | performance doesn't regress | `bench/` | manually, before and after perf work |
| Static analysis | lint-level bugs | clang-tidy, scan-build | CI, not every build |

### 9.1 Unit tests with Criterion

**Structure:** one file per module, one Criterion suite per module (`Test(wal, torn_tail_every_offset)`). Every bug fix gets a test that failed before the fix.

**Criterion features worth using (Criterion docs):**
- **`cr_assert` vs `cr_expect`.** `assert` stops the test; `expect` records the failure and continues. Use `expect` for checking many fields of one result.
- **New assertion API**: `#include <criterion/new/assert.h>`, then `cr_assert(eq(i64, a, b))`. It's labelled "experimental"; pick it or the classic `cr_assert_eq` and stay consistent.
- **Floats:**
  - Stored values: compare the **bits** (`u64`) to prove round-trips are bit-exact.
  - Computed aggregates: use `ieee_ulp_eq` (the docs suggest 4 ULP as a general-purpose tolerance), or `epsilon_eq` near zero.
- **Fixtures:** `.init` and `.fini` per test, or `TestSuite(name, .init = …)` for a whole suite. Create a fresh in-memory VFS and database in `.init`.
- **Parameterized tests:** `ParameterizedTestParameters` + `ParameterizedTest`. Use them for tables of edge cases (all 64 bitstream widths). Memory the generator allocates **must** come from `cr_malloc` / `cr_free`.
- **Theories:** a cartesian product of data points, with `cr_assume` to skip combinations. Good for label-validation rules.
- **`.timeout`:** put one on anything that could loop forever, such as replay over corrupt input.
- **`.signal`:** for deliberate-crash tests. Don't use it on tests you also want ASan to check, since an ASan abort would satisfy it.
- **Each test runs in its own process**, so one crash doesn't stop the suite.
- **CLI:**
  - `--filter 'wal/*'` runs one suite.
  - `-j0` sets jobs automatically.
  - `--verbose` for detail.
  - `--tap=FILE` or `--xml=FILE` for CI reports.
  - `-f` for fail-fast.
  - `--debug=lldb` to debug a test.

**Randomness:** a tiny seeded PRNG (e.g. splitmix64/xorshift, *not verified as a recommendation from a source*) in `tests/support/`. Print the seed on failure; `FROMAGE_TEST_SEED=…` reproduces it.

### 9.2 Unit and golden tests

- **Round-trip property tests** for every encoder/decoder pair: varint, LE helpers, bitstream, chunk, WAL record, sketch.
- **Boundary tables:** 0, 1, max, max−1, min, negative, the bucket edges of the delta-of-delta table (−63/64, −255/256, …), and 0/31/32/63/64 leading-zero cases.
- **Golden files:** after each format is designed, write one small fixture by hand (or generate it once and inspect it with a hex dump against `FORMAT.md`). Check it in, and test that decoding it gives known values *and* re-encoding gives identical bytes. A failing golden test means "you changed the format": bump the version deliberately or revert.

### 9.3 Integration, model-based and system tests

**Integration** (public API only, no `internal.h`):
- full write → query → close → reopen → query cycles on the in-memory VFS
- then the same tests on the real POSIX VFS in a temp directory

**Model-based testing** finds the most bugs per line of test code:
- Keep a **reference model**: a plain array of every `(series, ts, value)` ever written, with last-write-wins applied. Querying it is a linear scan, obviously correct.
- Generate random operation sequences: create series, write batches (including late points and duplicates), query random ranges and aggregations, checkpoint, close/reopen, and (once crash support exists) crash.
- After each query, compare fromage's answer with the model's. Print the seed and the operation log on mismatch.

**System tests:**
- Shell scripts in `tests/system/` that run the CLI (`insert`, `query`, `inspect`, `verify`) and diff the output against golden text, registered with CMake `add_test`.
- From Phase 11, a Python script that exports through Arrow into pyarrow and checks the values.

### 9.4 Crash and fault testing

Pillai et al. (OSDI 2014) ran their ALICE tool on 11 applications and found 60 crash vulnerabilities. ALICE records a workload's system calls, then builds every crash state the file system is allowed to produce and runs a checker on each. Their findings:
- The most common mistakes are **assuming ordering between syscalls** and assuming syscalls are atomic.
- Three applications needed appends to be content-atomic, and garbage in log tails broke them.
- Six needed a **directory fsync** they didn't do.
- SQLite in WAL mode had zero vulnerabilities.

Your tests must model exactly those failures. The loop below is a small ALICE.

**Tools, in `tests/support/`:**

| Tool | What it does |
|---|---|
| **Counting allocator** | fails the Nth allocation (once, or every call from N on) |
| **In-memory VFS** | keeps a "durable" copy and a "volatile" copy of each file. `sync` copies volatile to durable. `crash()` throws away volatile state |
| **Fault VFS shim** (wraps any VFS) | on the Nth operation: return `EIO` or `ENOSPC`, do a short write, tear the write (only a prefix lands), or fail `sync` |
| **Damage on crash** (options of the in-memory VFS) | discard unsynced writes entirely; keep a random prefix of the last unsynced write; apply unsynced writes in a random order; leave a size-extended file with zeroed or garbage data |
| **Sync-order checker** (later) | asserts invariants such as "no header-slot write before the main-file sync". This is SQLite's `test_journal` idea |

**The crash-enumeration loop:**
1. Run a scripted workload on the in-memory VFS once, and count I/O operations: K.
2. For N = 1 … K:
   1. Rerun with "crash after operation N" and one damage mode.
   2. Reopen and run `verify`.
   3. Check that the state is a **prefix** of the committed batches.
   4. Check that every batch acknowledged under `FULL` sync is present.
3. Repeat for each damage mode.

**The OOM and I/O-error loops** follow the same idea for allocations and I/O errors: fail at N, check the error is reported and the database is still usable or cleanly closable, and stop when N passes the operation count. Then run them inside crash recovery, which is SQLite's "compound failure" test.

**Real-world check (manual, occasional):** a script that writes in a loop while you kill the process with `kill -9` at random times, then runs `verify`. It doesn't simulate power loss, but it does exercise the real POSIX VFS.

### 9.5 Benchmarks

**Rules:**
- Release build, no sanitizers, `-O2 -g`.
- Same machine before and after; note the CPU, OS and filesystem in the results file.
- Commit the results (`bench/results/YYYY-MM-DD-<change>.md`) so you can see trends.
- Report the median and spread of several runs, never a single run.

**Harness:** a small C program per benchmark using `clock_gettime(CLOCK_MONOTONIC)`. Use **hyperfine** for whole-CLI runs:
- `--warmup` for warm-cache runs.
- `--prepare` before each timed run, e.g. to delete the database.
- `--export-markdown` or `--export-json` to save results.
- Commands now run without a shell by default; add `-S` (or `--shell=…`) if you need pipes.

**What to measure:**

| Metric | Phases | Notes |
|---|---|---|
| Ingest points/s | 3+ | batch size 1 / 100 / 10k × 1 / 1k / 100k series × sync mode |
| Bytes per sample | 5+ | per dataset; compare with Gorilla's 1.37 and Prometheus's 1–2 |
| Encode / decode ns per sample | 5+ | the chunk codec in isolation |
| Query latency | 7+ | 1 / 10 / 100 / 1000 series × 1 h / 1 d / 30 d; raw vs aggregated; cold vs warm cache |
| Open / recovery time | 4, 6 | vs WAL size and series count |
| Peak RSS | 3+ | macOS: `/usr/bin/time -l`; hyperfine `--metrics` reports peak resident memory |
| File size under retention | 9 | steady state stays under the limit |
| Quantile error | 10 | sketch rollups vs exact quantiles |

**Datasets** (from the Phase 3 generator):
- constant
- monotonic counter
- random-walk gauge
- regular timestamps with ±1 ms jitter
- 5% late points
- bursty gaps
- one wide series vs 100k narrow ones

**Baselines (the competition from §1):**
- SQLite in WAL mode with a `(series_id, ts, value)` table, `synchronous=NORMAL` and batched transactions
- appending CSV lines

If fromage isn't clearly better than SQLite on ingest rate and bytes per sample, that's the most important number in the project.

### 9.6 Fuzzing

**Setup (verified on this machine):**
- Apple clang **doesn't** ship libFuzzer: linking `-fsanitize=fuzzer` fails because `libclang_rt.fuzzer_osx.a` is missing.
- **Homebrew LLVM 23.1.6** works: `/opt/homebrew/opt/llvm/bin/clang -fsanitize=fuzzer,address,undefined`.
- In CMake, add a `FROMAGE_FUZZ` option that requires `CMAKE_C_COMPILER` to be that clang.
- Note: libFuzzer is in maintenance mode (bug fixes only), but still the standard tool (libFuzzer docs).

**Targets, added in their phases:**

| Target | Phase | Contract |
|---|---|---|
| `fuzz_wal_replay` | 4 | arbitrary bytes as a WAL file → replay must succeed or report corruption; never crash or leak |
| `fuzz_chunk_decode` | 5 | arbitrary bytes as a chunk → decode or `ECORRUPT` |
| `fuzz_chunk_roundtrip` | 5 | bytes → interpreted as samples → encode → decode → must be identical (differential) |
| `fuzz_open` | 6 | arbitrary bytes as a main file (+ empty WAL) → open, `verify`, query everything; never crash |
| `fuzz_labels` | 2/7 | bytes → label sets and matchers → `series_get` and queries; never crash |
| `fuzz_sketch_decode` | 10 | arbitrary sketch bytes |

**Practice:**
- The entry point is `int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)`.
- Return 0, or −1 to keep an input out of the corpus.
- Never `exit()`.
- Keep targets deterministic and fast.
- Keep a corpus per target in `fuzz/corpus/<target>/`. Seed it with your golden files and a few valid encodings. Minimise with `-merge=1`.
- Use a **dictionary** (`-dict=`) with your magic numbers and record-type bytes.
- Use `FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION` to skip CRC checks in fuzz builds, so the fuzzer reaches the decoders behind them.
- In CI, run each target **over its corpus only** (pass files instead of directories). That's a fast regression test. Real fuzzing runs locally, for hours.
- Every crash found becomes a corpus file and a unit test.

### 9.7 Sanitizers, leaks, analysis and coverage

All of these are in [§13](#13-tooling-the-bug-catching-toolbox), which covers what each catches, how to run it, and which preset uses it. Coverage in brief: `llvm-cov` + `llvm-profdata` through a coverage preset. Target full branch coverage on decoders, replay and recovery; SQLite treats the coverage build as "a test of the test suite".

### 9.8 CI pipeline (proposal for E5)

1. Format check (`clang-format --dry-run -Werror`).
2. Build + unit + integration + system tests on the E5 matrix: glibc gcc and clang, musl, aarch64, armv7 (QEMU); Debug with sanitizers.
3. Release build + tests (catches optimiser-exposed UB; SQLite compares output across optimisation levels).
4. Crash-enumeration suite.
5. Fuzz corpus replay.
6. Nightly: long model-based runs, longer fuzzing, coverage report, benchmarks (informational).

---

## 10. Prior art

Researched November 2026; details are from each project's README, docs and source.

| Project | Language, license | What it is | Lesson for fromage |
|---|---|---|---|
| **tsink** (github.com/h2337/tsink) | Rust, MIT | embedded TSDB: labels, WAL (64 MiB segments, high-watermark trimming), Gorilla + adaptive timestamp codecs, L0–L2 compaction, mmap reads, `memory_budget_bytes`, `cardinality_limit`. Grew a server, PromQL, clustering, RBAC and object storage within about 6 months | copy the memory-budget + cardinality-cap admission model; avoid the scope creep. No C ABI |
| **tstorage** (github.com/nakabonne/tstorage) | Go, Apache-2.0 | time partitions, each a mini-database; two writable in-memory partitions; late points sorted in at flush; varint delta-of-delta; mmapped read-only partitions with JSON metadata. Maintenance mode | partition-per-time-range makes retention trivial; avoid the heap-resident per-partition metadata (memory grows with cardinality) |
| **EmbedDB** (github.com/ubco-db/EmbedDB) | C, BSD-3 | microcontroller store: fixed-size records, strictly ascending keys, learned spline index, raw NOR/NAND/SD, about 4 KB RAM | the spline index over timestamps is a neat trick; a single ascending stream is too limited for labels |
| **loxdb** (github.com/Vanderhell/loxdb) | C99, MIT | KV + time series + tables for firmware; pre-registered fixed-capacity ring per stream; WAL; full-ring policies (drop oldest, downsample by averaging, …) | fixed per-stream budgets waste space; averaging on overflow destroys percentiles; evict whole blocks instead |
| **FlashDB** (github.com/armink/FlashDB) | C, Apache-2.0 | KV + TSDB on raw MCU flash, power-loss safe; rejects non-increasing timestamps | the most deployed C "TSDB on flash"; no labels or compression |
| **RRDtool** (oss.oetiker.ch/rrdtool) | C, GPL-2.0 | fixed-size round-robin archives; consolidation (AVERAGE/MIN/MAX/LAST) at write time; rejects updates older than the last one | copy the fixed-size guarantee; avoid lossy write-time consolidation (no late data, no correct percentiles) |
| **Apache TsFile** (tsfile.apache.org) | Java/C++/Python, Apache-2.0 | columnar time-series *file format* (pages → chunks → chunk groups → tail index) with Gorilla, Chimp, TS_2DIFF and more | a good reference for per-chunk statistics and a footer index; a possible export/cold format |
| **NanoTDB** | Go, MIT | single-binary edge TSDB server; WAL, append-only pages, min/max/avg rollups; no arbitrary out-of-order data | a server, not a library |
| SQLite / DuckDB | C / C++ | excellent embedded engines with no time-series-specific ingestion, retention or rollups | SQLite is the product model, and the benchmark baseline |

**The open position:** none of these projects is a stable-C-ABI library combining:
- Prometheus-style labels
- one main file + WAL
- late data within a bounded window
- size-capped retention by whole blocks
- mergeable sketch rollups
- a store-and-forward cursor

The C projects are microcontroller ring buffers, and the label-aware ones are Rust or Go and growing into servers.

---

## 11. Glossary

| Term | Meaning |
|---|---|
| **ADR** | Architecture Decision Record: a short file recording one decision, the options and why |
| **Block** | all chunks for one time window; retention drops whole blocks |
| **Canonical form** | the one byte encoding of a label set (sorted, empty values dropped), used for identity |
| **Cardinality** | the number of distinct series |
| **Checkpoint** | moving data from the head/WAL into the main file, then resetting the WAL |
| **Chunk** | a compressed run of samples from one series |
| **Compaction** | rewriting stored data: merging overlapping chunks, dropping deleted data |
| **Delta-of-delta** | the difference between consecutive timestamp deltas; 0 for regular intervals |
| **Head** | in-memory state for recent data |
| **Interning** | storing each distinct string once and referring to it by id |
| **OOO** | out-of-order: a sample older than the newest one already stored for its series |
| **Postings** | for each `label=value`, the sorted list of series refs that have it |
| **Rollup** | a downsampled version of data (e.g. 1-minute buckets) |
| **Salt** | a random value in the WAL header copied into records, so stale records from before a reset are recognisable |
| **Series** | metric name + label set; one sequence of samples |
| **Sketch** | a compact, mergeable summary of a distribution that answers quantile queries approximately |
| **Torn write** | a write that only partially reached the disk before a crash |
| **VFS** | Virtual File System: the table of I/O functions the engine calls instead of the OS directly |
| **WAL** | write-ahead log: changes are appended here (and synced) before the main file is touched |

---

## 12. Decision log

Fill in as you go. "Decided by" is the phase from §6.

| ID | Decision | Decided by | Proposal (short) | Your call | ADR |
|---|---|---|---|---|---|
| P1 | Positioning | 0 | embedded library for edge/desktop/tools | ✅ embedded library for embedded Linux devices (TVs, set-top boxes, gateways) | |
| P2 | Platforms | 0 | POSIX 64-bit now, 32-bit in CI, WASM/Windows later | ✅ Linux only: glibc + musl; x86-64, aarch64, armv7. Android and WASM later; never macOS or Windows | |
| P3 | License | 12 | MIT | | |
| P4 | Hard targets | 0 | table in §1 | | |
| P5 | Non-goals | 0 | list in §1 | | |
| P6 | Language standard | 0 | — | ✅ C11 everywhere, gcc ≥ 4.9; public header also C99/C++-clean (proposal); `_POSIX_C_SOURCE=200809L` | |
| M1 | String ownership | 2 | copy + intern | | |
| M2 | Series identity | 2 | sorted by bytes, empty = absent, dup = error | | |
| M3 | Metric name | 2 | API arg, stored as `__name__` | | |
| M4 | Name rules + limits | 2 | Prometheus + `.`; 64 / 255 / 4096 | | |
| M5 | Timestamp unit | 0 | int64 ns, buckets tuned for ns | | |
| M6 | Value types | 0 | double only; type field reserved | | |
| M7 | Multi-field rows | 6 | no; one value per series | | |
| M8 | NaN / staleness | 5 | bit-exact, no stale marker | | |
| M9 | Cardinality cap | 2 | `max_series`, default 100k | | |
| W1 | Out-of-order | 1 / 8 | accept in memory; `ooo_window` on disk | | |
| W2 | Duplicates | 1 | last write wins | | |
| W3 | Batch atomicity | 4 | batch = one commit | | |
| W4 | Too-old points | 9 | drop + count | | |
| W5 | Naming series in writes | 2 | handle + convenience wrapper | | |
| R1 | Range bounds | 1 | `[from, to)` | | |
| R2 | Bucket alignment | 7 | epoch-aligned, floor division | | |
| R3 | Result delivery | 1 | pull cursor | | |
| R4 | Matchers | 7 | `=`, `!=`; needs one positive | | |
| R5 | Aggregations | 7 | count…last, rate/increase, no extrapolation | | |
| R6 | Read consistency | 7 | snapshot at cursor creation | | |
| D1 | Files on disk | 4 | main + `-wal` | | |
| D2 | Main-file structure | 6 | CoW pages + 2 header slots | | |
| D3 | WAL format | 4 | logical records, len/type/crc, salted | | |
| D4 | Checksum | 4 | CRC32C | | |
| D5 | Sync modes | 4 | FULL/NORMAL/OFF, default NORMAL, F_FULLFSYNC | | |
| D6 | fsync failure | 4 | poison handle | | |
| D7 | Page size / CRC | 6 | 4096, CRC per page | | |
| D8 | I/O method | 6 | pread/pwrite + page cache | | |
| D9 | Checkpoint trigger | 6 | WAL size, memory, close, explicit | | |
| D10 | Byte order | 4 | little-endian via helpers | | |
| D11 | Format versioning | 6 | read/write versions, reserved zeros | | |
| D12 | Locking | 6 | exclusive lock, one handle | | |
| C1 | Timestamp codec | 5 | Gorilla-style buckets for ns + 64-bit escape | | |
| C2 | Value codec | 5 | Gorilla XOR; Chimp later | | |
| C3 | Chunk cut | 5 | 120 samples or block boundary | | |
| C4 | Extra compression | 9+ | none | | |
| I1 | Hash map | 2 | open addressing, linear probing | | |
| I2 | Hash function | 2 | FNV-1a 64 | | |
| I3 | Postings | 7 | sorted u32 arrays | | |
| I4 | Index persistence | 6 | rebuild at open | | |
| S1 | Retention clock | 9 | newest sample | | |
| S2 | Retention granularity | 9 | whole blocks | | |
| S3 | Size accounting | 9 | main + WAL, truncate free tail | | |
| S4 | Memory limit | 9 | early checkpoint → EFULL | | |
| S5 | Sketch | 10 | DDSketch, γ = 2^(2^−scale) | | |
| S6 | Rollup tiers | 10 | declared in options, computed at checkpoint | | |
| A1 | Errors | 0 | negative enum + errmsg, `FROMAGE_NODISCARD` | | |
| A2 | Handles | 0 | opaque + `uint32_t` series refs | | |
| A3 | Options evolution | 0 | `size` first field | | |
| A4 | Allocator hooks | 1 | yes, from day one | | |
| A5 | VFS | 4 | yes + in-memory + fault shim | | |
| A6 | Threading | 0 | caller-serialised | | |
| A7 | Visibility | 0 | `FROMAGE_API`, `-fvisibility=hidden`, `fmg_` | | |
| A8 | Export cursor | 11 | batch sequence numbers | | |
| E1 | Public header | 0 | `include/fromage.h` | | |
| E2 | Modules | 0 | one per concern | | |
| E3 | Style | 0 | pick 2 or 4 spaces, enforce in CI | | |
| E4 | Tests | — | **Criterion (decided)** | ✅ | |
| E5 | CI | 0 | glibc (gcc + clang), musl, aarch64, armv7 via QEMU; no macOS or Windows | | |
| E6 | Distribution | 12 | amalgamation + prebuilt static libraries per arch/libc | | |
| E7 | Bindings | 12 | Python → Go/Rust → WASM | | |
| E8 | macOS support | 0 | — | ✅ not supported | |
| E9 | Analysis tools | 0 | §13: warnings + ASan/UBSan always; tidy, analyzer, cppcheck, MSan, Valgrind in CI | | |
| E10 | Dev container | 0 | Ubuntu 26.04 image + Alpine (musl) image; tests behind `FROMAGE_BUILD_TESTS` | | |

---

## 13. Tooling: the bug-catching toolbox

You said it yourself: you like C but don't know it deeply. The fix isn't to be careful. It's to have machines check every build, so that segfaults, use-after-free and leaks are caught **the first time the code runs**, with a stack trace pointing at the line.

Old C projects rarely have this; a new one can have all of it from day one. Every tool below is free.

Tested in Docker in November 2026 *(verified)*:
- **Ubuntu 26.04 LTS:** gcc 15.2, clang 21.1.8, Valgrind 3.26, cppcheck.
- **Fedora 45:** gcc 16.2, clang 23.1.5, Valgrind 3.28, cppcheck 2.22.

The test programs had a deliberate use-after-free, double free, leak and uninitialised read. Each claim says which tool caught which bug.

### 13.1 Which tool catches which bug

| Bug | Caught at compile/analysis time by | Caught at run time by |
|---|---|---|
| **Use-after-free** | `gcc -fanalyzer` (verified: `-Wanalyzer-use-after-free`, CWE-416); clang static analyzer via clang-tidy (verified: `clang-analyzer-unix.Malloc`) | ASan; HWASan (verified on arm64); Valgrind (verified: "Invalid read") |
| **Double free** | `gcc -fanalyzer` (verified: CWE-415); cppcheck (verified: `doubleFree`); clang analyzer | ASan; Valgrind |
| **Heap/stack/global buffer overflow** | `-fstrict-flex-arrays=3` + `_FORTIFY_SOURCE=3` (partial); analyzers (some) | ASan; HWASan; Valgrind (heap only) |
| **Memory leak** | `gcc -fanalyzer` (`-Wanalyzer-malloc-leak`); clang analyzer | LSan: on by default in ASan on **Linux** (verified). Not with Apple clang (verified); with Homebrew clang it works. Also Valgrind |
| **Uninitialised read** | `-Wall` (`-Wuninitialized`, `-Wmaybe-uninitialized`); `-fanalyzer` | **MSan** (clang, Linux only; verified); Valgrind. `-ftrivial-auto-var-init=pattern` makes these bugs reproducible |
| **Signed overflow, bad shifts, misaligned access, bad float→int casts** | `-Wconversion`, `-Wshift-*` | UBSan, **only with `-fno-sanitize-recover=all`**; see 13.4 |
| **Null dereference** | `-Wnull-dereference`; analyzers | ASan (clean SEGV report with stack) |
| **Ignored error codes** | `FROMAGE_NODISCARD` (`warn_unused_result`) + `-Werror` | — |
| **Format-string bugs** | `-Wformat=2` | — |
| **Dangerous APIs** (`strcpy`, `sprintf`, …) | clang-tidy (`bugprone-*`, `cert-*`, `clang-analyzer-security.*`; verified it flags unsafe buffer functions) | — |
| **Data races** (only after threading, A6) | clang `-Wthread-safety` with lock annotations | TSan |
| **File descriptor leaks** | — | Valgrind `--track-fds=yes` |
| **Crash-consistency bugs** | none | only your crash tests ([§9.4](#94-crash-and-fault-testing)) |
| **Decoder bugs on hostile input** | none | fuzzing + ASan/UBSan ([§9.6](#96-fuzzing)) |

**The lesson of the table:** no single tool covers everything. The proposal is several cheap layers: warnings and ASan/UBSan on every build, analyzers before every push, and MSan, Valgrind and fuzzing in CI.

### 13.2 Compiler warnings: use both gcc and clang

gcc and clang warn about different things, and each has an analyzer the other lacks. Build with both (two presets); it costs nothing.

**Proposed warning set:**
- **Both compilers:**
  - `-Wall -Wextra -Wpedantic` (already set)
  - `-Wshadow -Wconversion` (already set)
  - `-Wstrict-prototypes -Wmissing-prototypes`. The second flags every non-`static` function that has no prior declaration, which enforces "everything not in a header is `static`".
  - `-Wvla -Wformat=2 -Wnull-dereference -Wimplicit-fallthrough -Wundef -Wdouble-promotion`
- **gcc only:** `-Wcast-align=strict -Wduplicated-cond -Wduplicated-branches -Wlogical-op`
- **clang only:** `-Wcast-align -Wcomma -Wunreachable-code`, and `-Wthread-safety` later.
- **CI:** `-Werror`. Locally, warnings stay warnings so you can iterate.

**Verified:** `-Wnull-dereference -Wvla -Wstrict-prototypes -Wformat=2 -Wcast-align=strict -Wimplicit-fallthrough -Werror` compiles cleanly on gcc 16, and the clang equivalents plus `-Wthread-safety` on clang 23. The other flags are long-standing gcc/clang warnings, but weren't tested here.

**How to use warnings well:**
- Read the warning's name in brackets (`[-Wsign-compare]`) and look it up.
- Fix the cause. Don't cast it away.
- Never disable a warning globally to fix one site. Use a local suppression, with a comment saying why.

### 13.3 Static analysis

| Tool | How to run | Notes |
|---|---|---|
| **GCC static analyzer** (`-fanalyzer`) | a separate preset that adds `-fanalyzer` and only compiles | C is its best-supported language. It explains each finding as a numbered path ("(1) allocated here … (4) freed here … (6) used here"); read the path. Slower than a normal build, so pre-push or CI. Verified: caught use-after-free and double free |
| **clang-tidy** | uses `compile_commands.json` (CMake already exports it); configured by a `.clang-tidy` file in the repo | Proposed checks: `bugprone-*`, `cert-*`, `clang-analyzer-*`, `misc-*`, `performance-*`, `portability-*`, and a few `readability-*` (e.g. `readability-function-size`). Turn off what's noisy for C, e.g. `bugprone-easily-swappable-parameters`. **clangd shows clang-tidy findings live in your editor**, the fastest feedback loop there is |
| **scan-build** (clang static analyzer, HTML report) | wrap the build: `scan-build cmake --build …` | the same engine as `clang-analyzer-*`, with clickable path reports. Occasional use |
| **cppcheck** | `cppcheck --project=build/compile_commands.json --enable=warning,performance,portability --inline-suppr` | a different engine, so different findings. Verified: caught `doubleFree` and `deallocret` |
| CodeQL (GitHub code scanning) | a GitHub Actions workflow | free for public repos *(not verified here)* |

**Rule (proposal):** analyzers are clean in CI. When one is wrong, suppress inline with a reason, so the suppression is reviewed like code.

### 13.4 Sanitizers

Sanitizers are compiler instrumentation: the program checks itself as it runs and stops at the exact bad access with a full report.

| Sanitizer | Catches | Where | Cost | Notes |
|---|---|---|---|---|
| **ASan** (AddressSanitizer) | overflows (heap, stack, globals), use-after-free, double free, use-after-return (with an option) | gcc + clang, Linux + macOS | ~2× slower *(typical figure, not measured here)* | the default Debug build (already) |
| **LSan** (LeakSanitizer) | leaks, reported at exit | built into ASan on Linux (verified); Homebrew clang on macOS (verified); **not** Apple clang (verified) | small | on Linux nothing extra is needed |
| **UBSan** (UndefinedBehaviorSanitizer) | signed overflow, shifts ≥ width, misaligned loads, null, out-of-range float→int, invalid enum/bool values … | gcc + clang | small | **Gotcha, verified:** by default UBSan *prints* the error and keeps running, exiting 0, so a test that hits UB still **passes**. `-fno-sanitize-recover=all` makes it abort. I added that flag to `CMakeLists.txt`; your Debug build now fails on UB |
| **MSan** (MemorySanitizer) | reads of uninitialised memory | **clang + Linux only** (verified on Fedora); can't be combined with ASan | ~3× *(not measured)* | Every linked library must be instrumented, or you get false reports. The Criterion library isn't, so run MSan on fuzz targets and a small plain-C test runner, or build Criterion from source with MSan *(the Criterion interaction wasn't tested here)* |
| **TSan** (ThreadSanitizer) | data races | gcc + clang | 5–15× *(not measured)* | only once threads exist (A6) |
| **HWASan** | like ASan, lower memory overhead | **arm64 Linux** only (verified in arm64 Docker) | | an alternative to ASan on arm64, e.g. Docker on your Mac |
| **Valgrind memcheck** | invalid reads/writes, uninitialised use, leaks, fd leaks | Linux (verified); no recompile needed | 20–50× *(not measured)* | can't run on an ASan build. Use a Debug build without sanitizers. `--leak-check=full --track-fds=yes --error-exitcode=1` |

**Runtime options**, set in the environment or the preset:
- `ASAN_OPTIONS=abort_on_error=1:detect_stack_use_after_return=1:strict_string_checks=1:detect_leaks=1`
- `UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`

These are standard sanitizer runtime options; check each against the sanitizer docs when you set them up.

**How to read an ASan report.** It tells a story in three stacks:
1. The first line says *what* happened (`heap-use-after-free`, `heap-buffer-overflow`, `stack-use-after-return` …).
2. The first stack says where the bad access happened.
3. "freed by thread T0 here" says *who freed it*.
4. "previously allocated by thread T0 here" says *who allocated it*.

Start reading from the frames in your own code. With `abort_on_error=1`, a debugger stops right at the report.

### 13.5 Hardening flags (Release and CI)

Hardening doesn't find bugs; it limits the damage if one ships. Use it in Release presets. Sanitizers are for finding bugs.

| Flag | Effect |
|---|---|
| `-D_FORTIFY_SOURCE=3` | glibc checks buffer sizes in `memcpy`, `snprintf` etc. where it can work them out. Needs `-O1` or higher |
| `-fstack-protector-strong` | stack canaries |
| `-fstrict-flex-arrays=3` | only true `[]` flexible arrays are treated as unbounded, which makes bounds checking precise |
| `-ftrivial-auto-var-init=pattern` (Debug) / `=zero` (Release) | uninitialised stack variables get a fixed pattern (bugs become reproducible) or zero (bugs become harmless) |
| `-fhardened` (GCC 14+) | one switch enabling a curated set of hardening options |

**Verified:** all of these compile with `-Werror` on gcc 16, and all but `-fhardened` (gcc-only) on clang 23.

### 13.6 Debuggers and profilers

| Tool | Use |
|---|---|
| **gdb** (Linux) / **lldb** (macOS) | the essentials: `break`, `run`, `bt` (backtrace), `frame N`, `print`, `next`/`step`, and **`watch`**, which stops when a memory location changes. That's how you find who corrupts a byte. Criterion can launch a test under them (`--debug=gdb`) |
| **rr** (Linux, x86-64) | records a run, then replays it **backwards**: `reverse-continue` to a watchpoint finds who wrote a value. Very effective for heisenbugs. It needs CPU performance counters, which often aren't available in VMs, containers or on ARM. Packaged in Ubuntu 26.04 (rr 5.9, verified), but test it on your laptop with `rr record /bin/true` |
| **Valgrind massif / callgrind** | heap-usage profile over time; call-graph CPU profile |
| **perf** (Linux) / **Instruments** (macOS) | sampling CPU profilers for benchmarks |
| **Compiler Explorer** (godbolt.org) | see what the compiler made of your code |

### 13.7 Fuzzers

- **libFuzzer** comes with clang on Linux (verified, Fedora clang 23) and with Homebrew clang on macOS (verified). It's in maintenance mode, but still the standard. See [§9.6](#96-fuzzing) for targets and practice.
- **AFL++** can run the same `LLVMFuzzerTestOneInput` harness with different mutation strategies. Worth trying once the libFuzzer corpus stops growing *(not verified here)*.
- Occasionally run fuzz targets under **MSan** too (Linux), since uninitialised reads in decoders are common.

### 13.8 Editor and day-to-day ergonomics

- **clangd** (the language server for VS Code, Neovim, CLion and others) reads `compile_commands.json`. CMake already writes it to `build/`; point clangd at it with a `.clangd` file or a symlink. You get go-to-definition, inline errors and live **clang-tidy** findings.
- **clang-format** on save. CI checks with `clang-format --dry-run -Werror`.
- **Ninja** (`-G Ninja`) for faster builds; **ccache** to avoid recompiling unchanged files.
- **A pre-push hook or script:** format check, clang-tidy on changed files, the `-fanalyzer` build, the gcc build and the tests.

### 13.9 Dev container and presets

**Dev container (E10).**

Ubuntu 26.04 LTS with these packages installed, and fromage built and tested with both compilers *(verified)*:
- `gcc clang libclang-rt-dev cmake ninja-build libcriterion-dev pkg-config`
- `valgrind gdb clang-tidy clang-format cppcheck`

Add later: `rr`, `llvm` (for `llvm-cov`/`llvm-profdata`), `python3` (system tests, pyarrow).

Notes:
- Use a separate build directory per environment (`build-linux/` vs `build/`). CMake caches are tied to one toolchain.
- Docker on your Mac runs **linux/arm64**. Your Linux laptop is probably **x86-64**, so CI should cover both architectures.
- On Fedora the C Criterion package doesn't exist (`ghc-criterion` is an unrelated Haskell library), which is why Ubuntu is proposed.

**CMakePresets.json (proposal).** One named preset per way of building, so you never retype flags:

| Preset | Compiler | Build type and flags | Used for |
|---|---|---|---|
| `dev` | clang | Debug, ASan + UBSan (non-recovering), `-ftrivial-auto-var-init=pattern` | default, every build |
| `dev-gcc` | gcc | the same | second compiler |
| `analyze` | gcc | `-fanalyzer`, compile only | pre-push, CI |
| `msan` | clang | Debug, MSan (Linux) | CI |
| `valgrind` | gcc | Debug, no sanitizers; tests run under Valgrind (CTest has a memcheck mode) | CI |
| `fuzz` | clang | libFuzzer + ASan + UBSan, `FROMAGE_FUZZ=ON` | fuzzing sessions, CI corpus replay |
| `coverage` | clang | `-fprofile-instr-generate -fcoverage-mapping` | nightly |
| `release` | gcc + clang | `-O2`, hardening flags, `-Werror` | CI, packaging |
| `bench` | clang | `-O2 -g`, no sanitizers | benchmarks |
| `tsan` | clang | ThreadSanitizer | later (A6) |

### 13.10 The daily loop

1. Write code with clangd showing warnings and clang-tidy findings inline.
2. Build and test with the `dev` preset (ASan + UBSan + LSan) after every small change.
3. **When something crashes:**
   1. Read the sanitizer report (13.4).
   2. Write a failing test that reproduces it.
   3. Fix it.
   4. Keep the test.
4. Before pushing: format check, clang-tidy, the `analyze` preset, the `dev-gcc` preset.
5. CI runs everything else: MSan, Valgrind, Release with hardening, corpus replay, crash enumeration.

If this loop is in place before Phase 1, most memory bugs you write will be caught within seconds of the first run, which is the whole point.
