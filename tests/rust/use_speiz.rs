// SPDX-License-Identifier: MIT
use std::ffi::{c_int, c_void};
use std::slice;

const BLOCK_SIZE: usize = 128;
const BLOCK_COUNT: usize = 2;

type Chip = [[u8; BLOCK_SIZE]; BLOCK_COUNT];

/// Only C looks inside a speiz_log_t. It is smaller than this.
type Log = [u64; 16];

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
#[derive(Default)]
struct ChunkHeader {
    first_time: u64,
    boot_id: u32,
    payload_size: u16,
    series: u8,
    second_try: bool,
    payload_crc: u32,
    payload_off: u32,
}

extern "C" {
    fn speiz_log_open(log: *mut Log, flash: *const Flash, schema_hash: u32) -> c_int;
    fn speiz_log_append(log: *mut Log, header: *mut ChunkHeader, chunk: *mut u8) -> c_int;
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

    let mut log: Log = [0; 16];
    let mut chunk = *b"18 free bytes herehello";
    let mut header = ChunkHeader {
        first_time: 0x1122334455667788,
        payload_size: 5,
        ..Default::default()
    };
    assert_eq!(unsafe { speiz_log_open(&mut log, &flash, 0) }, 0);
    assert_eq!(unsafe { speiz_log_append(&mut log, &mut header, chunk.as_mut_ptr()) }, 0);

    assert_eq!(&chip[0][..2], b"SP");
    assert_eq!(chip[0][16..24], 0x1122334455667788u64.to_le_bytes());
    assert!(chip[0].windows(5).any(|bytes| bytes == b"hello"));
    assert_eq!(chip[1], [0; BLOCK_SIZE]);
}
