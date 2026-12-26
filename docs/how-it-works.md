# How speiz works

Read this before the code. The exact bytes are in [`format.md`](format.md).

## The idea

Flash has two rules: a write can only turn 1 bits into 0 bits, and only a whole block can be erased.
So speiz never changes old data. It writes behind the newest data, and when the flash is full, it
erases the oldest block.

```
flash:  | block 5 | block 6 | block 7 | block 4 |     block 4 is the oldest and is erased next

block:  | header | chunk | chunk | chunk | erased ... |

chunk:  | header | number of samples | values --> | <-- times |
```

- A **sample** is a time and a value.
- A **chunk** holds up to 256 compressed samples of one series.
- A **block** is what the flash erases at once, often 4 KB. It holds chunks of all series.

## Reading order

Each file only uses files above it. Read the `.h` first, then the `.c`, then the test names in
`tests/`, which say what must work.

| | File | What it does |
|---|---|---|
| 1 | `include/speiz.h` | The three functions that the user writes for their flash: read, prog, erase |
| | **Storage** | |
| 2 | `speiz_bytes.h` | Puts numbers into bytes and gets them back |
| 3 | `speiz_crc32c` | Checksum, notices damaged data |
| 4 | `speiz_block` | The header at the start of a block, and the order of the blocks |
| 5 | `speiz_chunk` | The header of a chunk, and finding the next valid chunk |
| 6 | `speiz_reader` | Goes through all chunks, from the oldest to the newest |
| 7 | `speiz_log` | Decides where to write: open, append, and which block is erased next |
| | **Compression** | |
| 8 | `speiz_bits` | Writes and reads single bits |
| 9 | `speiz_rlgr` | Stores small numbers in few bits |
| 10 | `speiz_codec` | Turns samples into small numbers, and those into a payload |

Storage and compression do not know each other. The public API will connect them.

In a hurry? Read `speiz_log_append` and `speiz_encoder_add`. Everything else exists for these two.

## What happens

**A sample arrives** (`speiz_encoder_add`). Only the change since the last value is stored, and for
times only the change of the step. Sensors change slowly, so these are mostly 0 or very small.

**A chunk is saved** (`speiz_log_append`).

1. The header is put in front of the payload, with a checksum over both.
2. The chunk is written behind the newest one and then searched like a reader would do it. Only if
   it is found, it counts as saved (`save_chunk`).
3. If there is no room for it or it is not found, the next block is erased and tried
   (`start_next_block`). That is the oldest one.

**The device starts** (`speiz_log_open`). The newest block with a chunk is searched. Then all its
chunks are read, and writing continues behind them.

**Data is read** (`speiz_reader_next`). Blocks in the order of their numbers, and in each block one
chunk after the other.

## Why it works this way

| Problem | Solution |
|---|---|
| The power fails during a write | The checksum is wrong, so the reader skips the chunk. The next one is written behind it |
| The power fails in a new block before its first chunk is saved | Blocks without a chunk do not count. The newest chunk stays in `newest`, and its block is never erased |
| Erasing fails and leaves old chunks behind | The checksum of a chunk includes the one of its block, so they do not count |
| Writing a chunk fails, but it is readable | The second try is marked (`second_try`), and the reader skips the copy |
| The connection to the flash breaks | After 4 failed blocks nothing is written until the next start. Then the same 4 blocks are tried again, so the rest of the history stays |
| A firmware update uses other flash settings or another format | Both are in every block header, and speiz refuses to open |
| The clock is set back | The block and boot numbers give the order, not the time |

## What it does not promise

- After a failed `speiz_log_append` the chunk can be appended again. If the log was opened or
  another chunk was appended in between, it may be read twice.
- A read error right after writing looks like a failed write. Then the oldest block may be erased
  earlier than needed.
- If the power fails during the first chunk of a new block, the block is erased once more. If that
  happens at every start, it wears out early.
- With more than three broken blocks next to each other, saving stops. The history stays readable.
