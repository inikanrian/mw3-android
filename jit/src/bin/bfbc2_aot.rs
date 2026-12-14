//! Host AOT cross-compiler for Battlefield: Bad Company 2 (`BFBC2Game.exe` -> ARM64 AOT bundle).
//!
//! Reads the user's own PC `BFBC2Game.exe` (read-only; never modifies disk), transparently
//! unpacks SteamStub v2.1 `.bind` in memory if present (leaving DRM-free builds untouched),
//! discovers all `.text` function entry points, compiles them ahead-of-time in parallel via
//! Cranelift to relocatable ARM64 (`aarch64-linux-android`) machine code, and emits a
//! `BFBC2001` bundle linked into `libbfbc2recomp.so` (`.rodata.aot_bundle`). Any
//! unharvested/dynamic target seamlessly falls back to on-device Lazy JIT at runtime.

use acjit::cache::{write_header, write_record};
use acjit::decoder::{decode_function, MappedPe32};
use acjit::lower::{aarch64_android_isa, compile_function, compile_function_for_isa, CompiledCode};
use iced_x86::{FlowControl, OpKind};
use std::collections::{BTreeSet, VecDeque};
use std::env;
use std::fs::{self, File};
use std::io::BufWriter;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Mutex;
use std::time::Instant;

#[no_mangle]
pub extern "C" fn ac_jit_try_host(_va: u32, _ret: u32, _next: *mut u32) -> i32 { 0 }
#[no_mangle]
pub extern "C" fn ac_jit_is_eh_va(_va: u32) -> i32 { 0 }
#[no_mangle]
pub extern "C" fn ac_jit_resolve_host_shim(_va: u32) -> usize { 0 }
#[no_mangle]
pub extern "C" fn ac_jit_invoke_shim(_fn_ptr: usize) {}
#[no_mangle]
pub extern "C" fn ac_jit_fatal_unresolved(va: u32, from: u32) -> ! {
    panic!("offline AOT stub ac_jit_fatal_unresolved(0x{va:08x}, 0x{from:08x})");
}
#[no_mangle]
pub extern "C" fn ac_jit_fatal_unimpl(va: u32, _desc: *const core::ffi::c_char) -> ! {
    panic!("offline AOT stub ac_jit_fatal_unimpl(0x{va:08x})");
}
#[no_mangle]
pub extern "C" fn tm_machine_yield() {}

fn rd16(b: &[u8], o: usize) -> u16 { u16::from_le_bytes(b[o..o + 2].try_into().unwrap()) }
fn rd32(b: &[u8], o: usize) -> u32 { u32::from_le_bytes(b[o..o + 4].try_into().unwrap()) }
fn wr32(b: &mut [u8], o: usize, v: u32) { b[o..o + 4].copy_from_slice(&v.to_le_bytes()); }

/* ---- Clean-room FIPS-197 AES-256-CBC for in-memory SteamStub v2.1 unpacking ---- */
const SBOX: [u8; 256] = [
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
];
const RSBOX: [u8; 256] = [
    0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
    0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
    0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
    0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
    0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
    0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
    0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
    0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
    0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
    0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
    0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
    0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
    0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
    0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
    0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
    0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d,
];

fn xtime(x: u8) -> u8 { (x << 1) ^ (((x >> 7) & 1) * 0x1b) }
fn gmul(mut x: u8, mut y: u8) -> u8 {
    let mut r = 0u8;
    for _ in 0..8 {
        if (y & 1) != 0 { r ^= x; }
        x = xtime(x);
        y >>= 1;
    }
    r
}
fn aes256_expand_key(key: &[u8]) -> [u8; 240] {
    let mut rk = [0u8; 240];
    rk[..32].copy_from_slice(&key[..32]);
    let mut rcon = 1u8;
    for i in 8..60 {
        let mut t = [rk[(i - 1) * 4], rk[(i - 1) * 4 + 1], rk[(i - 1) * 4 + 2], rk[(i - 1) * 4 + 3]];
        if i % 8 == 0 {
            let tmp = t[0];
            t[0] = SBOX[t[1] as usize] ^ rcon;
            t[1] = SBOX[t[2] as usize];
            t[2] = SBOX[t[3] as usize];
            t[3] = SBOX[tmp as usize];
            rcon = xtime(rcon);
        } else if i % 8 == 4 {
            for b in &mut t { *b = SBOX[*b as usize]; }
        }
        for j in 0..4 { rk[i * 4 + j] = rk[(i - 8) * 4 + j] ^ t[j]; }
    }
    rk
}
fn aes256_dec_block(rk: &[u8; 240], inp: &[u8]) -> [u8; 16] {
    let mut s = [0u8; 16];
    for i in 0..16 { s[i] = inp[i] ^ rk[14 * 16 + i]; }
    for r in (0..14).rev() {
        let t = s[13]; s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
        s.swap(2, 10); s.swap(6, 14);
        let t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
        for i in 0..16 { s[i] = RSBOX[s[i] as usize] ^ rk[r * 16 + i]; }
        if r > 0 {
            for c in 0..4 {
                let (a0, a1, a2, a3) = (s[c * 4], s[c * 4 + 1], s[c * 4 + 2], s[c * 4 + 3]);
                s[c * 4]     = gmul(a0, 0x0e) ^ gmul(a1, 0x0b) ^ gmul(a2, 0x0d) ^ gmul(a3, 0x09);
                s[c * 4 + 1] = gmul(a0, 0x09) ^ gmul(a1, 0x0e) ^ gmul(a2, 0x0b) ^ gmul(a3, 0x0d);
                s[c * 4 + 2] = gmul(a0, 0x0d) ^ gmul(a1, 0x09) ^ gmul(a2, 0x0e) ^ gmul(a3, 0x0b);
                s[c * 4 + 3] = gmul(a0, 0x0b) ^ gmul(a1, 0x0d) ^ gmul(a2, 0x09) ^ gmul(a3, 0x0e);
            }
        }
    }
    s
}
fn rolling_xor(src: &[u8], mut k: u32) -> Vec<u8> {
    let mut dst = vec![0u8; src.len()];
    let mut i = 0;
    while i + 4 <= src.len() {
        let c = rd32(src, i);
        wr32(&mut dst, i, c ^ k);
        k = c;
        i += 4;
    }
    dst
}

fn try_unpack_steamstub_v21(image: &mut [u8], base: u32, entry_rva: u32) -> Option<u32> {
    let ep = entry_rva as usize;
    if ep < 0x1000 || ep + 0x80 >= image.len() { return None; }
    let stub = &image[ep..ep + 0x80];
    if !(stub[0] == 0x53 && stub[1] == 0x51 && stub[2] == 0x52 && stub[3] == 0x56
        && stub[4] == 0x57 && stub[5] == 0x55 && stub[6] == 0x8B && stub[7] == 0xEC)
    {
        return None;
    }
    let (mut hdr1_va, mut xor_key1, mut hdr1_dwords) = (0u32, 0u32, 0xD9u32);
    for i in 8..0x60 {
        if stub[i] == 0xC7 && stub[i + 1] == 0x85 {
            let disp = rd32(stub, i + 2) as i32;
            let imm = rd32(stub, i + 6);
            if disp == -0x88 && hdr1_va == 0 { hdr1_va = imm; }
            else if disp == -0x42C && xor_key1 == 0 { xor_key1 = imm; }
        } else if stub[i] == 0xB9 && hdr1_va != 0 && xor_key1 == 0 {
            let cnt = rd32(stub, i + 1);
            if (0x40..=0x400).contains(&cnt) { hdr1_dwords = cnt; }
        }
    }
    let hdr1_sz = (hdr1_dwords * 4) as usize;
    if hdr1_va < base || ((hdr1_va - base) as usize) + hdr1_sz > image.len() { return None; }
    let h1_off = (hdr1_va - base) as usize;
    let hdr1 = rolling_xor(&image[h1_off..h1_off + hdr1_sz], xor_key1);
    let xor_key2 = rd32(&hdr1, 0x20);
    let hdr2_va = rd32(&hdr1, 0x24);
    let hdr2_sz = rd32(&hdr1, 0x28) as usize;
    if hdr2_sz < 0x1000 || hdr2_sz > 0x10000 || hdr2_va < base || ((hdr2_va - base) as usize) + hdr2_sz > image.len() {
        return None;
    }
    let h2_off = (hdr2_va - base) as usize;
    let hdr2 = rolling_xor(&image[h2_off..h2_off + hdr2_sz], xor_key2);
    let text_va = rd32(&hdr2, 0x14);
    let key_len = rd32(&hdr2, 0xC4);
    let enc_sz = rd32(&hdr2, 0xC8) as usize;
    let hdr_oep = rd32(&hdr2, 0x12C);
    if key_len != 32 || enc_sz < 32 || (enc_sz & 15) != 0
        || text_va < base + 0x1000 || ((text_va - base) as usize) + enc_sz + 16 > image.len()
    {
        return None;
    }
    let rk = aes256_expand_key(&hdr2[0xF70..0xF90]);
    let aes_iv = &hdr2[0x64C..0x65C];
    let t_off = (text_va - base) as usize;
    let tail_pt = aes256_dec_block(&rk, &image[t_off + enc_sz - 16..t_off + enc_sz]);
    for j in 0..16 {
        if (tail_pt[j] ^ image[t_off + enc_sz - 32 + j]) != 16 { return None; }
    }
    let plain_sz = enc_sz - 16;
    let mut plain = vec![0u8; plain_sz];
    let mut prev_ct = [0u8; 16];
    prev_ct.copy_from_slice(aes_iv);
    let mut off = 0;
    while off < plain_sz {
        let cur_ct = &image[t_off + off..t_off + off + 16];
        let pt = aes256_dec_block(&rk, cur_ct);
        for j in 0..16 { plain[off + j] = pt[j] ^ prev_ct[j]; }
        prev_ct.copy_from_slice(cur_ct);
        off += 16;
    }
    image[t_off..t_off + 16].fill(0xCC);
    image[t_off + 16..t_off + 16 + plain_sz].copy_from_slice(&plain);
    eprintln!(
        "[bfbc2-aot] SteamStub v2.1 unpacked in memory: .text=0x{:08x} ({} bytes) OEP=0x{:08x}",
        text_va + 16, plain_sz, hdr_oep
    );
    Some(hdr_oep)
}

struct VirtualPe32 {
    name: String,
    image: Vec<u8>,
    base: u32,
    seeds: BTreeSet<u32>,
}

fn map_pe32(name: &str, raw: &[u8]) -> Result<VirtualPe32, String> {
    if raw.len() < 0x100 || &raw[0..2] != b"MZ" {
        return Err(format!("{name}: not a valid MZ/PE32 file"));
    }
    let pe_off = rd32(raw, 0x3c) as usize;
    if pe_off + 24 + 96 > raw.len() || &raw[pe_off..pe_off + 4] != b"PE\0\0" {
        return Err(format!("{name}: missing PE header"));
    }
    if rd16(raw, pe_off + 4) != 0x014c {
        return Err(format!("{name}: not an x86-32 (I386) PE"));
    }
    let nsec = rd16(raw, pe_off + 6) as usize;
    let opt_sz = rd16(raw, pe_off + 20) as usize;
    let opt = pe_off + 24;
    let entry_rva = rd32(raw, opt + 16);
    let base = rd32(raw, opt + 28);
    let soi = rd32(raw, opt + 56) as usize;
    let soh = rd32(raw, opt + 60) as usize;
    let mut image = vec![0u8; soi];
    let hdr_copy = soh.min(raw.len()).min(soi);
    image[..hdr_copy].copy_from_slice(&raw[..hdr_copy]);

    let sec_off = opt + opt_sz;
    for i in 0..nsec {
        let s = sec_off + i * 40;
        if s + 40 > raw.len() { break; }
        let vaddr = rd32(raw, s + 12) as usize;
        let rsize = rd32(raw, s + 16) as usize;
        let rptr = rd32(raw, s + 20) as usize;
        if rsize == 0 || rptr >= raw.len() || vaddr >= soi { continue; }
        let n = rsize.min(raw.len() - rptr).min(soi - vaddr);
        image[vaddr..vaddr + n].copy_from_slice(&raw[rptr..rptr + n]);
    }

    let oep_va = try_unpack_steamstub_v21(&mut image, base, entry_rva)
        .unwrap_or_else(|| base.wrapping_add(entry_rva));

    let pe = unsafe { MappedPe32::from_memory(base, image.as_ptr(), image.len()) };
    let mut seeds = BTreeSet::new();
    if pe.contains_code(oep_va) { seeds.insert(oep_va); }

    let num_dd = rd32(&image, opt + 92) as usize;
    let dd = opt + 96;
    if num_dd > 10 && dd + 11 * 8 <= soi {
        let lc_rva = rd32(&image, dd + 10 * 8) as usize;
        if lc_rva > 0 && lc_rva + 72 <= soi && rd32(&image, lc_rva) >= 72 {
            let seh_va = rd32(&image, lc_rva + 64);
            let seh_cnt = rd32(&image, lc_rva + 68) as usize;
            if seh_va >= base && seh_cnt <= 65536 {
                let off = (seh_va - base) as usize;
                if off + seh_cnt * 4 <= soi {
                    for i in 0..seh_cnt {
                        let h = base.wrapping_add(rd32(&image, off + i * 4));
                        if pe.contains_code(h) { seeds.insert(h); }
                    }
                }
            }
        }
    }

    // Limit scan to executable .text (excluding .bind wrapper if present)
    let text_lo = 0x1010usize.min(soi);
    let text_hi = {
        let mut end = ((pe.code_hi - base) as usize).min(soi);
        for i in 0..nsec {
            let s = sec_off + i * 40;
            if s + 40 <= raw.len() && &raw[s..s + 5] == b".text" {
                let va = rd32(raw, s + 12) as usize;
                let vsz = rd32(raw, s + 8) as usize;
                end = (va + vsz).min(soi);
                break;
            }
        }
        end
    };

    // Scan .rdata for function pointers (vtables, CRT init tables, callbacks)
    for i in 0..nsec {
        let s = sec_off + i * 40;
        if s + 40 <= raw.len() && &raw[s..s + 6] == b".rdata" {
            let va = rd32(raw, s + 12) as usize;
            let vsz = rd32(raw, s + 8) as usize;
            let mut p = va;
            let end = (va + vsz).min(soi);
            while p + 4 <= end {
                let v = rd32(&image, p);
                if v >= base + text_lo as u32 && v < base + text_hi as u32 {
                    let o = (v - base) as usize;
                    let b0 = image[o];
                    if b0 != 0xCC && b0 != 0x00 && (o == text_lo || matches!(image[o - 1], 0xCC | 0x90 | 0xC3)) {
                        seeds.insert(v);
                    }
                }
                p += 4;
            }
        }
    }

    // Prologue scan across .text
    let mut off = text_lo;
    while off + 4 <= text_hi {
        let prev_pad = off == text_lo || matches!(image[off - 1], 0xCC | 0x90 | 0xC3);
        if prev_pad {
            let (b0, b1, b2) = (image[off], image[off + 1], image[off + 2]);
            let is_prologue = (b0 == 0x55 && b1 == 0x8B && b2 == 0xEC)
                || (b0 == 0x55 && b1 == 0x89 && b2 == 0xE5)
                || (b0 == 0x83 && b1 == 0xEC)
                || (b0 == 0x81 && b1 == 0xEC)
                || (b0 == 0x6A && b1 == 0xFF && b2 == 0x68)
                || (b0 == 0x8B && b1 == 0x44 && b2 == 0x24)
                || (b0 == 0x56 && b1 == 0x8B && b2 == 0xF1);
            if is_prologue { seeds.insert(base.wrapping_add(off as u32)); }
        }
        off += 1;
    }

    Ok(VirtualPe32 { name: name.to_string(), image, base, seeds })
}

fn discover_call_targets(pe: &MappedPe32, initial: &BTreeSet<u32>, text_hi: u32) -> Vec<u32> {
    let mut all = initial.clone();
    let mut queue: VecDeque<u32> = initial.iter().copied().collect();
    while let Some(va) = queue.pop_front() {
        let Ok(decoded) = decode_function(pe, va, |_| false) else { continue; };
        for ins in decoded.instructions.values() {
            if ins.flow_control() == FlowControl::Call
                && ins.op_count() == 1
                && matches!(ins.op0_kind(), OpKind::NearBranch32 | OpKind::NearBranch16)
            {
                let target = ins.near_branch_target() as u32;
                if target >= pe.base + 0x1010 && target < text_hi && !all.contains(&target) {
                    if pe.slice_from(target, 1).map(|b| b.first() != Some(&0xCC)).unwrap_or(false) {
                        all.insert(target);
                        queue.push_back(target);
                    }
                }
            }
        }
    }
    all.into_iter().collect()
}

fn find_ci(dir: &Path, name: &str) -> Option<PathBuf> {
    let want = name.to_ascii_lowercase();
    let Ok(rd) = fs::read_dir(dir) else { return None; };
    for ent in rd.flatten() {
        let p = ent.path();
        if p.is_file() {
            if let Some(f) = p.file_name().and_then(|s| s.to_str()) {
                if f.to_ascii_lowercase() == want { return Some(p); }
            }
        }
    }
    None
}

fn usage() -> ! {
    eprintln!("usage: bfbc2-aot <BFBC2Game.exe | game-dir> <output.bin> [--target aarch64|host] [--jobs N]");
    std::process::exit(2);
}

fn main() {
    let args: Vec<String> = env::args().skip(1).collect();
    if args.len() < 2 { usage(); }
    let input = PathBuf::from(&args[0]);
    let output = PathBuf::from(&args[1]);
    let mut use_aarch64 = true;
    let mut jobs = std::thread::available_parallelism().map(|n| n.get()).unwrap_or(4);

    let mut i = 2;
    while i < args.len() {
        match args[i].as_str() {
            "--target" => {
                i += 1;
                let t = args.get(i).unwrap_or_else(|| usage());
                use_aarch64 = match t.as_str() {
                    "aarch64" | "arm64" => true,
                    "host" => false,
                    _ => usage(),
                };
            }
            "--jobs" => {
                i += 1;
                jobs = args.get(i).and_then(|s| s.parse::<usize>().ok()).unwrap_or_else(|| usage());
            }
            _ => usage(),
        }
        i += 1;
    }

    let exe_path = if input.is_file() {
        input
    } else if input.is_dir() {
        find_ci(&input, "BFBC2Game.exe").unwrap_or_else(|| {
            eprintln!("[bfbc2-aot] BFBC2Game.exe not found in {}", input.display());
            std::process::exit(1);
        })
    } else {
        eprintln!("[bfbc2-aot] input does not exist: {}", input.display());
        std::process::exit(1);
    };

    let t0 = Instant::now();
    let exe_raw = fs::read(&exe_path).unwrap_or_else(|e| {
        eprintln!("[bfbc2-aot] failed to read {}: {e}", exe_path.display());
        std::process::exit(1);
    });
    let m = map_pe32("BFBC2Game.exe", &exe_raw).unwrap_or_else(|e| {
        eprintln!("[bfbc2-aot] error: {e}");
        std::process::exit(1);
    });

    if let Some(parent) = output.parent() {
        let _ = fs::create_dir_all(parent);
    }
    let out_file = File::create(&output).unwrap_or_else(|e| {
        eprintln!("[bfbc2-aot] create {}: {e}", output.display());
        std::process::exit(1);
    });
    let writer = Mutex::new(BufWriter::with_capacity(4 * 1024 * 1024, out_file));
    write_header(&mut *writer.lock().unwrap(), m.image.len() as u64).unwrap();

    let pe = unsafe { MappedPe32::from_memory(m.base, m.image.as_ptr(), m.image.len()) };
    let text_hi = m.base + 0x0138_7000u32.min(m.image.len() as u32);
    let targets = discover_call_targets(&pe, &m.seeds, text_hi);
    eprintln!(
        "[bfbc2-aot] module={} base=0x{:08x} size=0x{:06x} seeds={} total_targets={}",
        m.name, pe.base, pe.size, m.seeds.len(), targets.len()
    );

    let isa = if use_aarch64 { Some(aarch64_android_isa()) } else { None };
    let compiled = AtomicUsize::new(0);
    let decode_skipped = AtomicUsize::new(0);
    let compile_skipped = AtomicUsize::new(0);
    let panics_caught = AtomicUsize::new(0);
    let code_bytes = AtomicUsize::new(0);
    let next_idx = AtomicUsize::new(0);

    std::thread::scope(|s| {
        for _ in 0..jobs.max(1) {
            s.spawn(|| {
                let mut batch: Vec<(u32, CompiledCode)> = Vec::with_capacity(64);
                loop {
                    let idx = next_idx.fetch_add(1, Ordering::Relaxed);
                    if idx >= targets.len() { break; }
                    let va = targets[idx];
                    let res = catch_unwind(AssertUnwindSafe(|| {
                        let decoded = match decode_function(&pe, va, |_| false) {
                            Ok(d) => d,
                            Err(_) => return Ok(None),
                        };
                        let cc = match isa {
                            Some(target_isa) => compile_function_for_isa(&decoded, target_isa),
                            None => compile_function(&decoded),
                        };
                        match cc { Ok(c) => Ok(Some(c)), Err(_) => Err(()) }
                    }));
                    match res {
                        Ok(Ok(Some(cc))) => {
                            let len = cc.bytes.len();
                            batch.push((va, cc));
                            let n = compiled.fetch_add(1, Ordering::Relaxed) + 1;
                            code_bytes.fetch_add(len, Ordering::Relaxed);
                            if n % 10_000 == 0 {
                                eprintln!("[bfbc2-aot] progress: {n} functions compiled...");
                            }
                        }
                        Ok(Ok(None)) => { decode_skipped.fetch_add(1, Ordering::Relaxed); }
                        Ok(Err(()))  => { compile_skipped.fetch_add(1, Ordering::Relaxed); }
                        Err(_)       => { panics_caught.fetch_add(1, Ordering::Relaxed); }
                    }
                    if batch.len() >= 64 {
                        let mut w = writer.lock().unwrap();
                        for (bva, bcc) in batch.drain(..) { let _ = write_record(&mut *w, bva, 0, &bcc); }
                    }
                }
                if !batch.is_empty() {
                    let mut w = writer.lock().unwrap();
                    for (bva, bcc) in batch.drain(..) { let _ = write_record(&mut *w, bva, 0, &bcc); }
                }
            });
        }
    });

    {
        use std::io::Write;
        writer.lock().unwrap().flush().unwrap();
    }
    let out_len = fs::metadata(&output).map(|md| md.len()).unwrap_or(0);
    let n_comp = compiled.load(Ordering::Relaxed);
    eprintln!(
        "[bfbc2-aot] done in {:.1}s: compiled={}/{} (decode_skip={}, compile_skip={}, panics={}) code={:.1} MiB bundle={:.1} MiB -> {}",
        t0.elapsed().as_secs_f64(),
        n_comp,
        targets.len(),
        decode_skipped.load(Ordering::Relaxed),
        compile_skipped.load(Ordering::Relaxed),
        panics_caught.load(Ordering::Relaxed),
        code_bytes.load(Ordering::Relaxed) as f64 / (1024.0 * 1024.0),
        out_len as f64 / (1024.0 * 1024.0),
        output.display()
    );
    if n_comp == 0 {
        eprintln!("[bfbc2-aot] error: 0 functions compiled");
        std::process::exit(1);
    }
}
