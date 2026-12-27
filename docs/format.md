# The format on flash

Everything that speiz writes, so that other programs can read a copy of the flash. The format has
its own version number, now 1. After version 0.1 of the library it goes up with every change. Before
version 1.0 of the library this can happen at any time, and then older data cannot be read anymore.

- Numbers with a fixed size are unsigned and have their lowest byte first.
- A **varint** takes as many bytes as the number needs. Each byte holds 7 bits, the highest ones
  first, and all bytes except the last have their top bit set. 200 is `81 48`.
- **Zigzag** makes signed numbers unsigned: 0, -1, 1, -2, 2 become 0, 1, 2, 3, 4.
- Checksums are CRC-32C. `crc32c(0, "123456789")` is `E3069283`. Pass a result in again to continue
  over more data.

## Blocks

The flash is divided into blocks of `block_size` bytes, a power of two from 128 bytes to 16 MB. A
block that is in use starts with this header. Chunks of samples follow, and the rest of the block is
erased, which reads as `FF`.

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | `SP` |
| 2 | 1 | Format version: 1 |
| 3 | 1 | `prog_size`: 1, 2, 4, 8, 16 or 32 |
| 4 | 4 | `block_size` |
| 8 | 4 | Block number, starts at 1 and goes up with every new block |
| 12 | 4 | Boot number, goes up when the device restarts. Starts that saved no chunk do not count |
| 16 | 8 | Start time, the times of the chunks are relative to it |
| 24 | 4 | Not used, 0 |
| 28 | 4 | Checksum of bytes 0 to 27 |

Without a correct checksum there is nothing to read in the block. The settings are the same in every
block. A program that does not know them looks for the first correct header, every 128 bytes. speiz
refuses to open flash with another format version or other settings, and erases nothing. It only
notices other settings if a block with a correct header starts at the same address with both.

Read the blocks in the order of their numbers, not in their order on the chip. No number is used
twice: with a new block every second they last for 136 years.

## Chunks

A chunk holds up to 256 samples of one series. The first one starts right behind the block header.
Every chunk is filled up with `FF` to a multiple of `prog_size`. No checksum covers these bytes.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Checksum |
| 4 | 1 | Bits 0 to 6: series, 127 is reserved for the library. Bit 7: the next field exists |
| 5 | 0 to 2 | Restarts since the block was started, times 2, plus 1 for a second try, a varint. Both are 0 if this field does not exist |
| behind it | 1 | Number of samples minus 1 |
| behind it | 1 to 2 | Payload size, a varint |
| behind it | 1 to 10 | Time of the first sample minus the start time of the block, a zigzag varint |
| behind it | payload size | Payload |

The checksum is `crc32c(crc32c(0, payload) ^ block_checksum, header)`, where `header` is everything
from offset 4 to the payload, and `block_checksum` is the last field of the block header. This way a
chunk only counts in the block that it was written for. Times are unsigned, have 64 bits and wrap
around. The boot number of a chunk is the one of its block plus the restarts.

The id of a sample is `block_number << 32 | chunk_offset << 8 | place`. The offset counts from the
start of the block, and the first sample of a chunk has place 0.

To find all chunks of a block:

1. Start right behind the block header.
2. There is a chunk if the payload size is not 0 or 16383 (erased bytes), the chunk ends inside the
   block, and the checksum is correct. Continue behind it, at the next multiple of `prog_size`.
3. If there is none, the bytes here are damaged or unused, for example because the power failed.
   Continue `prog_size` bytes further.
4. Stop when the rest of the block is erased. This is where speiz writes the next chunk.

If speiz cannot read a chunk back after writing it, it writes the samples again into another block
and marks them as a second try. Later both copies may be readable. Skip a second try if the chunk
that was read before it, also in another block, has the same series, number of samples, first time,
boot number and `crc32c(0, payload)`. The start times of the two blocks can be different, so compare
the calculated times. If newer samples were added before the second try, the copies are not equal,
and the older samples come twice.

## Payload

A payload is two lists of numbers. The values are read forwards from the first byte, and the times
backwards from the last byte. Every byte and every number starts with its highest bit. A list ends
with 0 bits up to a whole byte.

| List | First number | Every other number |
|---|---|---|
| Values | zigzag of the first value | zigzag of the change since the value before |
| Times | first step: second time minus first time | zigzag of the change since the step before |

Values are signed and steps are unsigned. Both have 32 bits and wrap around, so a step of `FFFFFFFF`
is 4294967295. If the clock goes back, a new chunk starts. The first time is in the chunk header, so
a single sample has no list of times.

The idea behind the next rules is explained in
[`how-it-works.md`](how-it-works.md#from-samples-to-bits).

A list starts with 6 bits that say how many bits the first number has, and then the number itself.
The next 4 bits times 8 are `run`, and the next 5 bits times 8 are `low`. In the code they are
`run_level` and `number_level`. Divisions round down. The other numbers follow like this:

- If `run` is below 8, there is one code, and it is the number. Add 3 to `run` if the number is 0,
  otherwise subtract 3.
- If not, one bit comes first:
  - 0: the next 2^(`run` / 8) numbers are 0. Add 4 to `run`.
  - 1: `run` / 8 bits say how many zeros come first. Then there is a code, and the number is the
    code plus 1. Subtract 6 from `run`.

A code starts with ones and a 0 that ends them:

- Up to 15 ones: the code is ones * 2^(`low` / 8) plus the next `low` / 8 bits. Subtract 2 from
  `low` if there were no ones. Add the number of ones if there were 2 or more.
- 16 ones, without a 0 behind them: the code is the next 32 bits. Add 16 to `low`.

`run` never leaves the range from 0 to 120, and `low` the range from 0 to 208: a result outside
becomes the limit. The number of samples in the header tells where a list ends. The last zeros can
be more than it needs.

## Example

The start of a block with two chunks. `block_size` is 128 and `prog_size` is 4. The device was
restarted between the chunks.

```
53 50                     "SP"
01                        format version 1
04                        prog_size 4
80 00 00 00               block_size 128
01 00 00 00               block number 1
01 00 00 00               boot number 1
E8 03 00 00 00 00 00 00   start time 1000
00 00 00 00               not used
A1 60 58 F8               checksum

05 A8 26 7C               checksum
03                        series 3
07                        8 samples
09                        payload size 9
00                        first time: 1000 + 0
27 5C 00 62 00            values
00 00 C0 1B               times
FF FF FF                  up to a multiple of 4

F2 5A 79 6C               checksum
84                        series 4, and the next field exists
02                        1 restart, times 2, so boot number 2
00                        1 sample
03                        payload size 3
87 68                     first time: 1000 + 500, because 1000 is the zigzag of 500
12 40 00                  value -5
FF FF FF                  up to a multiple of 4
```

The first chunk holds the values 215, 215, 216, 216, 216, 215, 215 and 215, one every 60 seconds.
These are the bits of its two lists:

```
values   001001 110101110    9 bits: 430, the zigzag of 215
         0000 00000          run = 0, low = 0
         0 110 0 0 10 0 0    0, 2, 0, 0, 1, 0, 0

times    000110 111100       6 bits: 60, the first step
         0000 00000          run = 0, low = 0
         0 0 0               three times 0, now run = 9
         0                   two zeros at once, now run = 13
         0                   two zeros at once, only one is needed
```

More exact bytes to test a reader with are in `tests/test_block.c`, `tests/test_chunk.c`,
`tests/test_rlgr.c` and `tests/test_codec.c`.
