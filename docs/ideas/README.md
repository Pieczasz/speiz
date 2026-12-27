# Ideas for more speed

speiz is made to use little flash, RAM and code. Speed comes after that, so these ideas can wait
until after 1.0. Until then, code that is easy to read wins.

The numbers are instructions per sample on a simulated Cortex-M0, with 64 samples per chunk,
measured in December 2026. The flash was an array, so a real chip takes longer. Measure again on a
real board before choosing.

| Now | Air temperature | Compressor pressure | Car battery voltage |
|---|---|---|---|
| `speiz_add`, average | 1359 | 1882 | 2285 |
| `speiz_add`, slowest one that does not save | 4169 | 3958 | 3909 |
| `speiz_read` | 3332 | 5954 | 5990 |

## Handle up to 8 bits at a time

`faster-bits.patch`, ready to use: `git apply docs/ideas/faster-bits.patch`

`speiz_put_bits` and `speiz_get_bits` now move one bit per loop. The patch moves as many bits as fit
in the current byte. The bytes on flash stay the same.

| With the patch | Air temperature | Compressor pressure | Car battery voltage |
|---|---|---|---|
| `speiz_add`, average | 1349 | 1744 | 2082 |
| `speiz_add`, slowest one that does not save | 2187 | 2068 | 2777 |
| `speiz_read` | 3135 | 4630 | 4339 |

It costs 86 bytes of code. All tests passed, with full coverage.

## Other ideas

| Idea | Gain | Cost |
|---|---|---|
| Compare the two looks of `speiz_read` with a simple sum instead of a checksum | 13 to 23% fewer instructions for reading | 42 bytes of code |
| Skip chunks outside the wanted time range before decoding | probably the largest for long histories, not measured | belongs in the public API |
| Read through a 32-bit window, on top of the patch | about 9% less decoding, measured with an older decoder | 8 bytes more RAM, harder to read |
| CRC with a 1 KB table | 6 to 9% fewer instructions for reading | 948 bytes of code |

After each change, `test_format_stays_the_same` must still pass.
