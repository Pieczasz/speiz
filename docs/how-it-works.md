# How speiz works

Read this before the code. It takes about 10 minutes. [`how-to-use.md`](how-to-use.md) is for people
who only want to use speiz, and the exact bytes on flash are in [`format.md`](format.md).

## The idea

Flash has two rules: a write can only turn 1 bits into 0 bits, and only a whole block can be erased,
which turns all its bits back into 1. So speiz never changes old data, it always writes behind the
newest data. The blocks form a ring: after the last one comes the first one again. When the flash is
full, the oldest block is erased and used again. This way all blocks wear out equally.

```
flash:    | block no. 5 | no. 6 | no. 7 | no. 4 |     no. 4 is the oldest and is erased next

block:    | header | chunk | chunk | chunk | erased ... |

chunk:    | header | payload |

payload:  | values --> | <-- times |
```

- A **sample** is a time and a value. A **series** is all samples of one sensor.
- A **chunk** holds up to 256 samples of one series. Its **payload** is these samples, compressed.
- A **block** is what the flash erases at once, often 4 KB. It holds chunks of all series. Every
  new block gets the next number, so the numbers tell which one is older.

## The parts

The arrows are the way of the data: down when writing, and up when reading. No part uses one that is
above it.

```
  speiz_add, speiz_save                        speiz_read
             |                                     ^
 +-----------v-------------------------------------|-----------+
 | speiz.c                                                     |
 | when to save                                  looks twice   |
 +-----------|-------------------------------------^-----------+
             |                                     |
 +-----------v-----------+                         |
 | speiz_slots           |                         |
 | waiting in RAM        |                         |
 +-----------|-----------+                         |
             |                                     |
 +-----------v-----------+             +-----------|-----------+
 | speiz_codec, encoder  |             | speiz_codec, decoder  |
 | speiz_rlgr            |             | speiz_rlgr            |    compression
 | speiz_bits            |             | speiz_bits            |
 +-----------|-----------+             +-----------^-----------+
             | payload                             | where the payload is
 +-----------v-----------+             +-----------|-----------+
 | speiz_log             |             | speiz_reader          |
 | where to write        |             | which chunk is next   |
 +-----------|-----------+             +-----------^-----------+
             |                                     |                  storage
 +-----------v-------------------------------------|-----------+
 | speiz_chunk     writes one chunk, finds the next one        |
 | speiz_block     the header and the order of the blocks      |
 | speiz_crc32c, speiz_bytes                                   |
 +-----------|-------------------------------------^-----------+
             | prog, erase                         | read
 +-----------v-------------------------------------|-----------+
 | speiz_flash_t   three functions that the user writes        |
 +-------------------------------------------------------------+
```

- For the storage a payload is just bytes. Compression only knows the header of a chunk, because
  the number of samples and the first time are in it.
- The decoder reads the payload straight from flash, 8 bytes at a time. So nobody needs a buffer for
  it.
- `speiz_reader` never writes, so it can also read a copy of the flash on a PC. To start at one
  chunk, it only asks the log which block was saved last.

## Reading order

Read the `.h` first, then the `.c`. In a `.c` file, a helper stands above the function that uses
it, because C must know a function before it is used. Helpers are marked `static`, so only this file
can use them. Start with the functions without `static`, in the order of the `.h`, and look up a
helper when it is called. Then read the test with the same name in `tests/`, because it shows how
the functions are used. Files without a folder are in `src/`.

1. `include/speiz.h` is all that a program sees. It has the public functions, and three functions
   that the user writes for their flash: read, prog, which means write, and erase. The structs at
   its end belong to the files below.
2. `port/flash_ram.c` is an example for these three functions, a fake flash in RAM for the tests.
   Read `speiz_flash_ram_init`, `ram_read`, `ram_prog` and `ram_erase`. It can also fail on purpose
   and lose its power during a write. Skip that for now.

**Storage**

3. `speiz_bytes` puts numbers into bytes and gets them back. The lowest 8 bits come first, so the
   bytes are the same on every processor. Only a varint is different: it holds 7 bits per byte, and
   the highest come first.
4. `speiz_crc32c` calculates a checksum over some bytes. If a bit changes later, the checksum does
   not fit anymore.
5. `speiz_block` writes and reads the 32 bytes at the start of each block. The table in
   [`format.md`](format.md#blocks) shows the fields. It also knows the order: `speiz_block_after` is
   the next block on the chip, and `speiz_block_next` the one that was started next.
6. `speiz_chunk` handles one chunk, see the table in [`format.md`](format.md#chunks).
   `speiz_chunk_write` writes a header and behind it the payload, in parts of at most 32 bytes.
   `speiz_chunk_find` finds the next valid chunk in a block. If a checksum does not fit, it moves
   one program unit further and tries again, because a chunk always starts with a new unit.
7. `speiz_reader` goes through all chunks, from the oldest to the newest. When a block has no more
   chunks, it goes on in the block that was started next. `speiz_reader_start` can start at any
   chunk. The tests of step 8 also test this file and `speiz_block_next`.
8. `speiz_log` decides where to write. `speiz_log_open` finds out where to continue after a start.
   `speiz_log_append` saves a chunk, and starts a new block if the current one is full or broken.
   After an error it opens the log again. This is the hardest file, so read
   [what happens on flash](#what-happens-on-flash) first. Its tests are `tests/test_log.c` and
   `tests/test_log_faults.c`. Both use `tests/log_helpers.h`, so read that before them. In the
   second one, the names of the tests are enough the first time.

**Compression**

9. `speiz_bits` writes single bits to RAM, and reads them from flash. It can also go backwards,
   because the times of a payload start at its end.
10. `speiz_rlgr` writes small numbers in few bits, see
    [from samples to bits](#from-samples-to-bits).
11. `speiz_codec` turns samples into small numbers, and those into a payload.
12. `speiz_slots` is the memory where samples wait until they are saved, see
    [what happens in RAM](#what-happens-in-ram).

**All together**

13. `speiz.c` has the public functions. `speiz_add` puts a sample into a slot, then saves every
    series that has reached a limit. `speiz_read` goes through the chunks behind an id and copies
    their samples. The tests are `tests/test_speiz.c`, `tests/test_speiz_read.c` and
    `tests/test_speiz_faults.c`, one for every promise in `speiz.h`. All three use
    `tests/speiz_helpers.h`.
14. `tests/story.h` plays a random story on a small device, for example "add 20 samples, cut the
    power while speiz writes, restart". After every step it compares what `speiz_read` returns with
    a list of all samples. `tests/test_stories.c` plays 300 stories, and `tests/fuzz/fuzz_speiz.c`
    as many as it can in a minute.
15. `tests/system/device.c` is the program of a whole device. Its flash chip is a file on the PC.
    `pull_the_plug.c` starts it in a simulator, kills it, and checks every sample on its flash, 50
    times. `ten_years.c` checks that all samples of ten years are uploaded once, and how often the
    blocks are erased for that.
16. The other programs in `tests/fuzz/` try unusual inputs for single parts, and flash with random
    bytes on it. `port/qemu/` starts programs on a simulated board.

Not sure why a line is there? Remove it and run `make test`. The name of the test that fails usually
tells you.

Some C that looks strange at first:

| C | Meaning |
|---|---|
| `*--end = x` | Move `end` one byte back, then write x there |
| `x = *p++` | Read the byte at `p`, then move `p` one byte further |
| `while ((found = f()) == 0)` | Call f, keep the result in `found`, and repeat while it is 0 |
| `0u - (x & 1u)` | All bits are 1 if x is odd, otherwise 0 |
| `(speiz_place_t){.block = 2}` | A new struct. All fields that are not named are 0 |
| `uint8_t bytes[20];` in a function | Not set to 0, it can hold anything |
| `uint8_t part[20]` as a parameter | Not a copy, the function changes the bytes of the caller |

## Words in the code

| Word | Meaning |
|---|---|
| prog | Short for "program", the flash word for writing. The smallest piece that can be written is a **program unit** of `prog_size` bytes |
| erased | All bits are 1, so every byte is `FF` |
| `block` | The place of a block on the chip, starting at 0 |
| `block_seq` | The number of a block, starting at 1. Every new block gets the next one |
| `off` | Offset: how many bytes behind the start of the block |
| `boot_id` | Boot number: one more than in the newest chunk. A start that saved nothing does not count |
| `first_time` | In a chunk: the time of its first sample. In a block: the time that its chunks count from |
| place | `block` and `off` together, and the header of the block |
| id | Where a sample is: the number of its block, the offset of its chunk, and its place in the chunk |
| crc | Checksum |
| varint | A number that only takes as many bytes as it needs |
| torn | Half written or half erased, because the power failed |

Functions that look for something return 1 if they found it, 0 if there is nothing, or an error.
Errors are negative numbers, and `include/speiz.h` lists all three. `speiz_log_open` and
`speiz_log_append` return 0 if it worked, or an error.

## What happens in RAM

A sample is compressed as soon as it comes. Then it waits in memory until its series is saved. All
series share this memory (`speiz_slots`). Each one has a slot, which is only as long as its samples
need:

```
| encoder | payload | encoder | payload | encoder | payload | free ... |
|<--- series 1 ---->|<--- series 7 ---->|<--- series 2 ---->|
```

The encoder is what `speiz_codec` needs to continue the payload behind it. When a payload grows,
everything behind it moves back.

If there is no room for one more sample, the fullest slot has to be saved first. That frees the most
memory, and the header of its chunk is shared by the most samples. Afterwards the slot is empty but
stays, because its encoder has learned how large the numbers of this series are. When all slots are
empty and another series needs the memory, all of them are removed.

Then `speiz_add` saves every series that has reached a limit. speiz has no clock, so the time of the
new sample is "now" for all series. The distance to it counts in both directions. Otherwise, if the
clock is set back by a day, a sample that waits would wait for one more day.

A sample stays in memory until it is on flash. So if saving fails, `speiz_add` still returns 0, and
the next call tries again. It only returns an error if the sample has no room before something is
saved: if the memory is full, or if its series needs a new chunk.

## What happens on flash

**A chunk is saved** (`speiz_log_append`).

1. The header is put together from its end to its start, because its size depends on the numbers in
   it. It starts with a checksum over itself and the payload.
2. The chunk is written in parts of at most 32 bytes, and no part crosses a multiple of 32
   (`write_parts`). Many chips cannot write across the end of a page, often 256 bytes, and many need
   aligned data. This way no `prog` has to care about it.
3. The chunk is searched for, like a reader would do it (`save_chunk`). It counts as saved if
   exactly this chunk is found, whatever `prog` returned. The search starts behind the last valid
   chunk, because the new bytes can complete a half written chunk in front of them, and then a
   reader misses the new one.
4. If it does not fit in the block, or is not found, the next block is erased and gets a header
   (`start_block`). Then the chunk is tried again there. That block is usually the oldest one.

**The device starts** (`speiz_log_open`). There is no list of chunks on flash. `find_newest` reads
the headers of all blocks, and usually the chunks of one or two. It looks again until it finds
nothing newer, because one damaged byte can hide the newest block. A chip that does not answer looks
erased, so at the end there must still be a block with a header (`check_answer`). Writing continues
in the block that was started last, behind everything in it. After 8191 restarts in one block, a new
one is started instead, because a chunk has only 13 bits for them.

**The flash fails** (`speiz_log_append`). An error is not the end, the next call just tries again.
Only a try that erases blocks for nothing wears out the flash, so these get rarer: after n failed
calls in a row, the next n / 8 calls return the error without trying.

**Data is read** (`speiz_read`). `speiz_reader` goes through the blocks in the order of their
numbers, and in each block from one chunk to the next. Damaged places are skipped. The id of a
sample tells where it is. So speiz can go on behind any id without a list, and because the blocks
are used in turn, it even knows where to look for the block with this number.

It reads no block that is newer than the last saved chunk. Such a block can be erased again, and
then another one gets the same number.

A chunk is read twice, first for its checksum and then for its samples. If a byte is damaged on the
way from the chip only the second time, a value would be wrong and nobody would notice. So
`speiz_read` repeats everything until two looks in a row give the same.

The log remembers two blocks, `current` and `newest_block`, and two places in `current`. Usually the
blocks are the same, and the places too:

```
| header | chunk | chunk | erased ...             current and newest_block
                         ^
                         current.off and write_off
```

But if the power fails before the first chunk of a new block is saved, they are different:

```
| header | chunk | chunk | chunk | chunk |        newest_block, is never erased
| header | half a chunk | erased ...              current, is filled next
         ^              ^
         current.off    write_off
```

A reader continues at `current.off`. The next chunk goes to `write_off`, behind the damage.

## Why it works this way

| Problem | Solution |
|---|---|
| The power fails during a write | The checksum is wrong, so the reader skips the chunk. The next one is written behind it |
| The power fails at every start, in a new block | The block with the newest chunk is never erased, so this costs at most the oldest block. The next chunk goes behind the damage, so the new block is only erased again when it is full |
| Erasing fails and leaves old chunks behind | The checksum of a chunk includes the one of its block, so they do not count |
| A chunk is written, but reading it back fails | It is saved again. The second try is marked (`second_try`), and the reader skips the copy |
| The connection to the flash breaks | Before a block is erased, its header is read. If that fails, nothing is erased. If the block looks erased, speiz looks for any other block with a header, because all of them look erased if the chip does not answer |
| Only writing fails | speiz stops after 4 failed blocks. The next call tries the same 4 again, so the rest of the history stays |
| The chip was not ready when the log was opened, so blocks looked erased | As long as the whole flash looks empty, the log is opened again before every save. Before a block is erased, its number is checked. If it is newer than all blocks that were found, it stays, and the next call opens the log again |
| A firmware update uses other flash settings or another format | Both are in every block header, and speiz refuses to open if they are different |
| The clock is set back | A new chunk is started. The order comes from the block numbers and the place in the block, not from the time |
| The clock starts at 0 after a restart | Every chunk has a boot number (`boot_id`), so it is clear which times belong together |

## From samples to bits

`speiz_codec` makes the numbers small, and `speiz_rlgr` writes small numbers in few bits. Here are
eight temperatures, one per minute, from `test_format_stays_the_same` in `tests/test_codec.c`:

```
value     215    215    216    216    216    215    215    215
change             0     +1      0      0     -1      0      0
zigzag             0      2      0      0      1      0      0
bits               0    110      0      0     10      0      0
```

1. Only the **change** since the value before is stored. The first value is stored in full.
2. **Zigzag** turns 0, -1, 1, -2, 2 into 0, 1, 2, 3, 4. So a small change in any direction becomes a
   small number.
3. The number n is written as n ones and a 0. So 0, the most common number, takes only one bit.

Times work the same way, but there the change of the **step** is stored. The step is the time
between two samples. Here it is always 60 seconds, so all changes are 0. The first time is in the
chunk header, and the first step is stored in full. The payload of these eight samples has 9 bytes,
instead of 96 with 8 bytes per time and 4 per value.

This alone would be bad for values that change a lot, or never. RLGR (run-length and Golomb-Rice
coding) adds three things:

- **Low bits.** The lowest k bits of a number are written as they are, and only the rest as ones.
  With k = 3, 13 is 1 * 8 + 5 and becomes `10 101`, which is 5 bits instead of 14.
- **Runs.** If nothing changes for a long time, a single 0 bit means 2^r zeros at once. If a run
  ends earlier, its length is written: with r = 3, `1 101` means 5 zeros and then another number.
- **Large jumps.** After 16 ones, all 32 bits of the number follow.

The best k and r depend on the sensor, so speiz learns them on the way. k goes up after two or more
ones and down after none. r goes up after zeros and down after other numbers. The decoder sees the
same numbers and learns the same, so a payload only stores the k and r that it starts with. In the
code, k is `low_bits` and r is `run_bits`. They are `number_level / 8` and `run_level / 8`, so they
change slowly.

A payload is complete after every sample, so it can be saved at any time. New values belong behind
the old ones and new times in front of the old ones, so `speiz_encoder_add` makes a gap in the
middle, and closes what is left of it:

```
| values --> | <-- times |                  before
| values --> |       gap       | <-- times |
| values -----> | <----- times |            after
```

The end of a run is not known yet when it starts, so the 0 for a full run is written at once. If the
run ends earlier, its length is written over that 0.

`speiz_encoder_has_room` tells if one more sample fits. If not, the payload has to be saved first,
and `speiz_encoder_restart` starts the next one.

## Which test answers which question

| Question | Answer |
|---|---|
| Does each part work alone? | `tests/test_codec.c` and the others that are named like a part |
| Is every promise in `speiz.h` true? | `tests/test_speiz.c`, `tests/test_speiz_read.c` and `tests/test_speiz_faults.c` |
| What if the power fails at any single write? | `tests/test_log_faults.c` and `tests/test_speiz_faults.c` |
| What about all the stories that nobody thought of? | `tests/test_stories.c` and `tests/fuzz/fuzz_speiz.c` |
| Can strange bytes on the flash break it? | The other programs in `tests/fuzz/` |
| Does a whole device survive when somebody pulls the plug? | `tests/system/pull_the_plug.c` |
| Does it still work after ten years, and with as little flash as before? | `tests/system/ten_years.c` |
| Does it run on a small 32-bit chip? | `make test-m0` runs most of the tests above on one |
| Does it work from C++ and Rust, and is the README right? | `make test-cpp`, `make test-rust` and `make test-readme` |
| Did the tests run every line, and try every condition both ways? | `make coverage` |
| Is the library still small, and without variables of its own? | `make size` and `make check-symbols` |

All of this runs on GitHub after every push. It cannot show how a real chip behaves.

## What it does not promise

- After an error of the flash a sample can come twice, with two ids. That happens if a chunk was
  written but could not be read back, and more samples were added before the next try, or if it was
  the first one on the chip.
- An error of the flash can also make the boot number go up, because the log is opened again.
- A read error right after writing looks like a failed write. Then the oldest block may be erased
  earlier than needed.
- If the header of the newest block goes bad later, this block is lost, and after a restart its
  number is used again. Then a server that knows samples of the old one misses new ones, at most one
  block, because their ids are lower.
- Saving stops if more than three blocks next to each other are broken, or if only one good block is
  left. The history stays readable.
