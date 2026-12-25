// SPDX-License-Identifier: MIT
use std::ffi::{c_int, c_void};
use std::slice;

const BLOCK_SIZE: usize = 128;
const BLOCK_COUNT: usize = 2;

type Chip = [[u8; BLOCK_SIZE]; BLOCK_COUNT];

/// Only C looks inside a speiz_ring_t. It is smaller than this.
type Ring = [u64; 16];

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

extern "C" {
    fn speiz_ring_scan(ring: *mut Ring, flash: *const Flash) -> c_int;
    fn speiz_ring_advance(ring: *mut Ring, boot_id: u32, first_time: u64, schema_hash: u32) -> c_int;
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

    let mut ring: Ring = [0; 16];
    assert_eq!(unsafe { speiz_ring_scan(&mut ring, &flash) }, 0);
    assert_eq!(unsafe { speiz_ring_advance(&mut ring, 1, 0x1122334455667788, 0) }, 0);

    assert_eq!(&chip[0][..4], b"SPEZ");
    assert_eq!(chip[0][16..24], 0x1122334455667788u64.to_le_bytes());
    assert_eq!(chip[0][32..], [0xFF; BLOCK_SIZE - 32]);
    assert_eq!(chip[1], [0; BLOCK_SIZE]);
}
