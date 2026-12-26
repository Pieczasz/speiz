# The format on flash

Everything that speiz writes, so that other programs can read a copy of the flash. The format has
its own version number, now 1, which goes up with every change. Until version 1.0 of the library
this can happen at any time, and then older data cannot be read anymore.

- Numbers with a fixed size are unsigned and have their lowest byte first.
- A **varint** takes as many bytes as the number needs. Each byte holds 7 bits, the highest ones
  first, and all bytes except the last have their top bit set. 200 is `81 48`.
- **Zigzag** makes signed numbers unsigned: 0, -1, 1, -2, 2 become 0, 1, 2, 3, 4.
- Checksums are CRC-32C. `crc32c(0, "123456789")` is `E3069283`. Pass a result in again to continue
  over more data.

## Blocks

Block n starts at byte n * `block_size`. If it is in use, it starts with this header. Chunks of
samples follow, and the rest of the block is erased, which reads as `FF`.

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | `SP` |
| 2 | 1 | Format version: 1 |
| 3 | 1 | `prog_size` |
| 4 | 4 | `block_size` |
| 8 | 4 | Block number, starts at 1 and goes up with every new block |
| 12 | 4 | Boot number, goes up when the device restarts. Starts that saved no chunk do not count |
| 16 | 8 | Start time, the times of the chunks are relative to it |
| 24 | 4 | Schema hash, the application's number for its list of series |
| 28 | 4 | Checksum of bytes 0 to 27 |

Without a correct checksum there is nothing to read in the block. The settings are the same in every
block, so a program that does not know them can take them from the first correct header. speiz
refuses to open flash with another format version or other settings, and erases nothing. It only
notices other settings if a block with a correct header starts at the same address with both.

Read the blocks in the order of their numbers, not in their order on the chip. The numbers never
start again: with a new block every second they last for 136 years.

## Chunks

A chunk holds up to 256 samples of one series. The first one starts right behind the block header.
Every chunk is filled up with `FF` to a multiple of `prog_size`.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Checksum |
| 4 | 1 | Bits 0 to 6: series, 127 is reserved for the library. Bit 7: the next field exists |
| 5 | 0 to 1 | Bits 0 to 6: restarts since the block was started, bit 7: second try. Both are 0 if this byte does not exist |
| behind it | 1 to 2 | Payload size, a varint |
| behind it | 1 to 10 | Time of the first sample minus the start time of the block, a zigzag varint |
| behind it | payload size | Payload |

The checksum is `crc32c(crc32c(0, payload) ^ block_checksum, header)`, where `header` is everything
from offset 4 to the payload, and `block_checksum` is the last field of the block header. This way a
chunk only counts in the block that it was written for. Times are calculated with 64 bits and wrap
around. The boot number of a chunk is the one of its block plus the restarts.

To find all chunks of a block:

1. Start right behind the block header.
2. There is a chunk if the payload size is not 0 or 16383, the chunk ends inside the block, and the
   checksum is correct. Continue behind it, at the next multiple of `prog_size`.
3. If there is none, the bytes here are damaged or unused, for example because the power failed.
   Continue `prog_size` bytes further.
4. Stop when the rest of the block is erased. This is where speiz writes the next chunk.

If speiz cannot read a chunk back after writing it, it writes the chunk again into another block and
sets the second-try bit. Later both copies may be readable. Skip a chunk with this bit if the chunk
that was read before it, also in another block, has the same series, first time, boot number and
`crc32c(0, payload)`.

## Payload

The first byte is the number of samples minus 1. Then come two lists of numbers. The values are read
forwards from the second byte, and the times backwards from the last byte. Every byte is read from
its highest bit to its lowest.

| List | First number | Every other number |
|---|---|---|
| Values | zigzag of the first value | zigzag of the change since the value before |
| Times | first step: second time minus first time | zigzag of the change since the step before |

Values and steps are calculated with 32 bits and wrap around. The first time is in the chunk header,
so a single sample has no list of times.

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

`run` stays between 0 and 120, and `low` between 0 and 208. The number of samples tells where a list
ends. The last zeros can be more than it needs.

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
FE CA 00 00               schema hash
09 B9 62 36               checksum

B5 16 60 D4               checksum
03                        series 3
0A                        payload size 10
00                        first time: 1000 + 0
07                        8 samples
27 5C 00 62 00            values
00 00 C0 1B               times
FF FF FF                  up to a multiple of 4

E7 AA C8 8A               checksum
84                        series 4, and the next byte exists
01                        1 restart, so boot number 2
04                        payload size 4
87 68                     first time: 1000 + 500, because 1000 is the zigzag of 500
00                        1 sample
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
