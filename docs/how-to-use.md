# How to use speiz

[`speiz.h`](../include/speiz.h) says what each function promises, and the
[README](../README.md#a-first-program) has a first program. This page answers the questions that
come after that.

## Saving

Samples wait in `memory` until their series reaches a limit. You set at least one:

- `save_after_samples = 16`: at most 15 samples of each sensor can be lost.
- `save_after_time = 900`: at most about the last 15 minutes can be lost, if your times are in
  seconds. With one sample per minute this costs about the same as 16 samples.
- With both, the limit that comes first counts.

What you should know:

- You choose the number of each sensor, from 0 to 126. It is stored with the samples, so the same
  number must always mean the same sensor, also after an update of your firmware.
- speiz has no clock. Every `speiz_add` checks the limits of all sensors, so a sample can wait a bit
  longer, until the next call. If all sensors stop, the last samples wait until you call
  `speiz_save`.
- All sensors need the same clock. If one is an hour ahead, `save_after_time` saves almost every
  sample alone.
- After an important sample, such as an alarm, call `speiz_save`. Also call it before you restart
  the device.
- Too little memory costs flash, but no samples. When it is full, the series that needs the most
  space is saved early. With less than 60 bytes per sensor almost every sample is saved alone, which
  can cost ten times as much flash, and no error tells you that. A sensor that has stopped also
  counts, until the device restarts.
- If the clock is set back by ten seconds, what waits is saved ten seconds later. If you call
  `speiz_save` before you set the clock, nothing waits longer.
- The numbers in the README are for `prog_size = 1`. With 4 a sample that is saved alone needs 15.4
  bytes instead of 13.4, because every chunk starts at a new unit.

## The unit of time

Use seconds if they are good enough. No clock is exactly on time, and a finer unit stores all of its
small errors. This is what a real temperature needs, with one sample per minute, 16 saved together,
and a clock that is off by up to 10 ms:

| Unit of `time` | Bytes per sample |
|---|---|
| seconds | 1.5 |
| milliseconds | 2.0 |
| microseconds | 3.3 |
| nanoseconds | 17.9 |

Nanoseconds are that bad because every sample is saved alone, whatever your limits are. This happens
if two samples of a series are more than 2^32 units apart: 4.3 seconds in nanoseconds, or 72 minutes
in microseconds.

## Errors

| Error | What it means | What to do |
|---|---|---|
| `SPEIZ_ERROR_FLASH` | The flash does not work right now | Just go on. speiz tries again, and the samples wait in memory |
| `SPEIZ_ERROR_FORMAT` | The history was written with other flash settings or by another version | Use the old settings again, or [start again](#starting-again) |
| `SPEIZ_ERROR_USAGE` | A mistake in the program | Look at the settings and at the number of the series |

- `speiz_add` returns 0 as soon as speiz has the sample, also if the flash is broken. It returns an
  error if other samples must be saved first, and that fails: because the memory is full, because
  256 samples of this sensor wait, or because its clock was set back. Then this sample was not
  taken. So use `speiz_save` to find out if the flash works, and report its error to your server.
- If writing fails, up to four of the oldest blocks can be lost, because speiz erases them to write
  there.
- speiz tries less often when it fails many times, so that a broken chip is not worn out even more.
  After 800 failed calls, the next 100 return the error without a try. Every `speiz_open` starts to
  count from 0 again.
- If only saving fails, `speiz_read` still finds everything that is on flash. If `speiz_open` has
  failed, it returns the error until a save works. So call `speiz_save` before an upload, and then
  upload in any case. A program that only reads calls `speiz_open` again.

## Uploading

```c
uint64_t last_id = ask_the_server();
int count;

while ((count = speiz_read(&history, last_id, samples, 32)) > 0 && send_to_server(samples, count)) {
  last_id = samples[count - 1].id;
}
```

- The server only remembers the id of the last sample that it got. If the connection breaks, the
  next upload goes on from there.
- Only 0 means that there is nothing more. Fewer samples than you asked for does not.
- The samples come in groups of one series, and each series is in the right order.
- You can add samples between two calls of `speiz_read`.
- Ids have gaps and need all 64 bits. A `speiz_sample_t` has 32 bytes, so if every byte costs money,
  send only what changes from one sample of a group to the next.
- If the next sample was overwritten already, speiz goes on with the oldest one. The server sees
  that as a gap in the times.
- After flash errors a sample can come twice, with two ids. It has the same series, time and value.

## Your flash

- `block_size` must be a power of two, and there must be at least two blocks. With two, speiz stops
  saving when one of them breaks. With more it goes on with the others.
- Once there is data on the flash, keep `block_size`, `block_count`, `prog_size` and the start
  address. speiz usually notices another `block_size` or `prog_size` and refuses to open. It cannot
  notice the rest.
- speiz erases other data in its blocks without asking. So give it blocks that nothing else uses.
- If other code uses the same chip or the same bus, lock it inside of your three functions.
- A chip that does not answer looks erased, for example when a cable is loose. While the device runs,
  `speiz_save` notices that and erases nothing. But at the start it looks like a new chip. So check
  the ID of the chip then, and return an error from `read` if it is wrong.
- Never return an error from `read` because data is damaged. speiz finds the damage itself, but it
  stops at an error, and that would be forever.
- If you use the flash inside of the microcontroller: some, such as STM32L4 and STM32G4, raise an
  interrupt (NMI) when data is read that was half written during a power cut. Handle it in your
  firmware and return 0 from `read`, because speiz reads such places again at every start.
- All blocks wear out equally. Two sensors with one sample per minute erase each block of a 16 KB
  flash 1,128 times in ten years. Flash survives 10,000 to 100,000 times.
- The checksums catch accidents, not tampering. Anyone who can reach the flash can read and change
  the data.

## How long the calls take

These times are calculated for a chip like the W25Q64 on a 20 MHz bus, with blocks of 4 KB. Nothing
was measured on a real board yet.

| Call | On the flash | Time |
|---|---|---|
| `speiz_add`, and the sample only waits | nothing | |
| `speiz_add` or `speiz_save`, and three sensors are saved | 6 writes | 0.5 ms |
| the same, and a new block starts | 6 writes, 1 erase | 46 ms |
| `speiz_open` with a full chip of 64 KB, 1 MB or 8 MB | up to 4,700 reads | 8, 20 or 90 ms |
| `speiz_read`, the next 32 samples | about 35 reads | 0.4 ms |
| `speiz_read`, and there is nothing newer | about 400 reads | 6 ms |
| `speiz_read` from the oldest sample on, 64 KB, 1 MB or 8 MB | up to 4,100 reads | 1, 12 or 80 ms |

- Three sensors with one sample per minute start a new block about twice a day. An erase usually
  takes 45 ms, but an old chip can need 400 ms.
- One call erases more than one block only if a block is broken, or if it saves more than fits in one.
- With blocks of 64 KB, `speiz_open` takes about 100 ms, and more than half a second if the power
  has failed often. The last `speiz_read` of an upload can take 60 ms.
- The first save on an empty chip looks at all blocks once more. With 8 MB that takes 30 ms.
- A call needs at most 470 bytes of stack on a Cortex-M0+, plus what your three functions need.

## Deep sleep

If a part of the RAM survives the sleep, like the RTC memory of an ESP32, put the `speiz_t`, the
`speiz_flash_t` and `memory` there. Then just go on after the sleep, without `speiz_open`. You can
also copy them there before the sleep, and back to the same addresses after it.

Otherwise, call `speiz_save` before every sleep and `speiz_open` after it. That works too, but a
sample that is saved alone needs about 15 bytes instead of 2.

## Interrupts and tasks

- Never call speiz in an interrupt, because an erase takes too long. Put the sample into a queue,
  and add it in your main loop or in a task.
- Only one call can run at a time, also for `speiz_read`. With several tasks, use one lock around
  all calls, or let one task do everything.
- Your three flash functions must not call speiz.

## Devices without a clock

`time` can be anything that goes up, like the seconds since the start. After a restart it begins at
0 again, but `boot` is higher, so nothing gets mixed up.

If the device learns the real time later, for example from the server, add it as a series of its
own: the time is still the seconds since the start, and the value is the real time. The server can
then calculate the real time of all samples with the same `boot`. Do it again from time to time,
because `boot` can also go up after a flash error.

## When the power fails

Some devices notice early that the power fails, and a capacitor keeps them running for a moment.
Then `speiz_save` can save what waits. That takes about 0.5 ms for three sensors. But some saves
start a new block, and that takes 45 ms or more. With 4 KB blocks it is about 1 of 100 saves that
write 40 bytes, and 1 of 27 that write 150. If the capacitor is too small for that, set the limits
as if you did not have it.

## Updating your firmware

You can change the limits and `memory` at any time. Before you change to another version of speiz,
upload everything. Until version 1.0 the new one may refuse to open the old history, and then you
have to start again.

## Starting again

To delete everything, or after `SPEIZ_ERROR_FORMAT`, erase all blocks and open the history again:

```c
for (uint32_t block = 0; block < flash.block_count; block++) {
  if (flash.erase(flash.ctx, block) != 0) {
    failed_blocks++; /* the old samples in this block are still there */
  }
}
speiz_open(&history, &config);
```

- With 8 MB this takes at least a minute and a half, so a watchdog needs to know.
- If the power fails before the end, speiz finds the samples in the other blocks again. So remember
  outside of these blocks that you have started, and then do it again.
- The ids start from the beginning. So the server must forget the last id, or see it as a new
  device.

## Reading the flash on a PC

`speiz_read` also works on a copy of the flash. Set `memory` to `NULL` and `memory_size` to 0, then
speiz never writes. [`tests/system/pull_the_plug.c`](../tests/system/pull_the_plug.c) does that.
