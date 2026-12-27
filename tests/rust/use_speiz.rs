// SPDX-License-Identifier: MIT
use std::ffi::{c_int, c_void};
use std::slice;

const BLOCK_SIZE: usize = 256;
const BLOCK_COUNT: usize = 4;
const TEMPERATURE: u32 = 0;
const HUMIDITY: u32 = 1;

type Chip = [[u8; BLOCK_SIZE]; BLOCK_COUNT];

/// Only C looks inside. A speiz_t has 112 bytes on a PC and 96 on a 32-bit chip.
#[repr(C)]
struct Speiz {
    private: [u64; 14],
    guard: u64,
}

#[repr(C)]
struct Flash {
    ctx: *mut c_void,
    block_size: u32,
    block_count: u32,
    prog_size: u16,
    read: extern "C" fn(*mut c_void, u32, u32, *mut c_void, u32) -> c_int,
    prog: extern "C" fn(*mut c_void, u32, u32, *const c_void, u32) -> c_int,
    erase: extern "C" fn(*mut c_void, u32) -> c_int,
}

#[repr(C)]
struct Config {
    flash: *const Flash,
    memory: *mut c_void,
    memory_size: u32,
    save_after_samples: u32,
    save_after_time: u64,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
struct Sample {
    id: u64,
    time: u64,
    value: i32,
    series: u32,
    boot: u32,
}

extern "C" {
    fn speiz_open(speiz: *mut Speiz, config: *const Config) -> c_int;
    fn speiz_add(speiz: *mut Speiz, series: u32, time: u64, value: i32) -> c_int;
    fn speiz_save(speiz: *mut Speiz) -> c_int;
    fn speiz_read(speiz: *const Speiz, after: u64, samples: *mut Sample, max: u32) -> c_int;
}

extern "C" fn read(ctx: *mut c_void, block: u32, off: u32, buf: *mut c_void, len: u32) -> c_int {
    let (chip, off, len) = (unsafe { &*ctx.cast::<Chip>() }, off as usize, len as usize);
    let buf = unsafe { slice::from_raw_parts_mut(buf.cast::<u8>(), len) };
    buf.copy_from_slice(&chip[block as usize][off..off + len]);
    0
}

extern "C" fn prog(ctx: *mut c_void, block: u32, off: u32, buf: *const c_void, len: u32) -> c_int {
    let (chip, off, len) = (unsafe { &mut *ctx.cast::<Chip>() }, off as usize, len as usize);
    let buf = unsafe { slice::from_raw_parts(buf.cast::<u8>(), len) };
    chip[block as usize][off..off + len].copy_from_slice(buf);
    0
}

extern "C" fn erase(ctx: *mut c_void, block: u32) -> c_int {
    let chip = unsafe { &mut *ctx.cast::<Chip>() };
    chip[block as usize].fill(0xFF);
    0
}

fn open(config: &Config) -> Speiz {
    let mut history = Speiz { private: [0; 14], guard: 42 };
    assert_eq!(unsafe { speiz_open(&mut history, config) }, 0);
    assert_eq!(history.guard, 42, "speiz_t has more than 112 bytes now");
    history
}

fn read_all(history: &Speiz) -> Vec<(u32, u64, i32)> {
    let mut found = Vec::new();
    let mut samples = [Sample::default(); 32];
    let mut last_id = 0;
    loop {
        let count = unsafe { speiz_read(history, last_id, samples.as_mut_ptr(), 32) };
        assert!(count >= 0);
        if count == 0 {
            return found;
        }
        for sample in &samples[..count as usize] {
            assert_eq!(sample.boot, 1);
            found.push((sample.series, sample.time, sample.value));
            last_id = sample.id;
        }
    }
}

fn main() {
    let mut chip: Chip = [[0; BLOCK_SIZE]; BLOCK_COUNT];
    let flash = Flash {
        ctx: (&mut chip as *mut Chip).cast(),
        block_size: BLOCK_SIZE as u32,
        block_count: BLOCK_COUNT as u32,
        prog_size: 1,
        read,
        prog,
        erase,
    };
    let mut memory = [0u8; 300];
    let config = Config {
        flash: &flash,
        memory: memory.as_mut_ptr().cast(),
        memory_size: memory.len() as u32,
        save_after_samples: 0,
        save_after_time: 900,
    };

    let mut history = open(&config);
    let mut added = Vec::new();
    for minute in 0..60 {
        for (series, value) in [(TEMPERATURE, 2150 + minute % 7), (HUMIDITY, 40)] {
            let time = minute as u64 * 60;
            assert_eq!(unsafe { speiz_add(&mut history, series, time, value) }, 0);
            added.push((series, time, value));
        }
    }
    assert_eq!(unsafe { speiz_save(&mut history) }, 0);

    // After a restart everything is still there. The series are mixed, so compare them sorted.
    let mut found = read_all(&open(&config));
    found.sort();
    added.sort();
    assert_eq!(found, added);
}
