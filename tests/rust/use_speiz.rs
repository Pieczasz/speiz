// SPDX-License-Identifier: MIT
use std::ffi::{c_int, c_void};
use std::slice;

const BLOCK_SIZE: usize = 64;
const BLOCK_COUNT: usize = 2;

type Chip = [[u8; BLOCK_SIZE]; BLOCK_COUNT];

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
    fn speiz_flash_write(flash: *const Flash, block: u32, off: u32, data: *const u8, len: u32) -> c_int;
    fn speiz_flash_check_erased(flash: *const Flash, block: u32, off: u32, erased: *mut bool) -> c_int;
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

fn is_erased(flash: &Flash, block: u32) -> bool {
    let mut erased = false;
    assert_eq!(unsafe { speiz_flash_check_erased(flash, block, 0, &mut erased) }, 0);
    erased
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

    assert!(!is_erased(&flash, 1));
    (flash.erase)(flash.ctx, 1);
    assert!(is_erased(&flash, 1));

    let data = *b"written by C, stored by Rust, longer than one buffer";
    assert_eq!(unsafe { speiz_flash_write(&flash, 1, 4, data.as_ptr(), data.len() as u32) }, 0);
    assert!(!is_erased(&flash, 1));
    assert_eq!(chip[1][4..4 + data.len()], data);
}
