# Ideas for more speed

speiz is made to use little flash, RAM and code. Speed comes after that, so these ideas can wait until
after 1.0. Until then, code that is easy to read wins.

The numbers are instructions on a simulated Cortex-M0, measured in December 2026. They are not real
speeds. Measure again on a real board before choosing.

## Handle up to 8 bits at a time

`faster-bits.patch`, ready to use: `git apply docs/ideas/faster-bits.patch`

`speiz_put_bits` and `speiz_get_bits` now move one bit per loop. The patch moves as many bits as fit
in the current byte. The bytes on flash stay the same.

| Per sample | Now | With the patch |
|---|---|---|
| Read, air temperature | 248 | 226 |
| Read, compressor pressure | 562 | 423 |
| Read, car battery voltage | 518 | 343 |
| Add, slowest sample | 2408 | 842 |

Reading a whole 64 KB log took 22% fewer instructions. It costs about 100 bytes of code. All tests
passed, with full coverage.

## Other ideas

| Idea | Gain | Cost |
|---|---|---|
| Skip chunks outside the wanted time range before decoding | probably the largest for long histories, not measured | belongs in the public API |
| Read through a 32-bit window, on top of the patch | about 9% less decoding | 8 bytes more RAM, harder to read |
| Rebuild the bit writers for every sample | 8 bytes less RAM per series | 82 bytes of code, 38 instructions per sample |
| CRC with a 1 KB table | 31% faster CRC, but reading only 1.3% faster | 948 bytes of code |

After each change, `test_format_stays_the_same` must still pass, or old data can no longer be read.
