//! Shared pieces: failure type, SHA-256, LZMA wrappers, the bit reader/writer with the
//! fixed message Huffman code, value coding helpers and the context table.
//! Ported from dmpack.c; the C file is the oracle and the comments name its functions.

use crate::dm26_tables::*;
use std::collections::HashMap;
use std::sync::OnceLock;

/// A parse or decode failure (C: `fail(why)` + longjmp).
#[derive(Debug, Clone, Copy)]
pub struct Fail(pub &'static str);
pub type Res<T> = Result<T, Fail>;

macro_rules! bail {
    ($s:expr) => {
        return Err($crate::common::Fail($s))
    };
}
pub(crate) use bail;

thread_local! {
    /// set on pack-dir / unpack-dir worker threads: die() must fail one file, not the batch
    pub static IN_BATCH: std::cell::Cell<bool> = const { std::cell::Cell::new(false) };
}

/// C: `die()`: message on stderr, exit status 2. On a batch worker it unwinds instead (with
/// the message as the payload), and the worker reports that one file as failed.
pub fn die(msg: &str) -> ! {
    if IN_BATCH.with(|b| b.get()) {
        std::panic::panic_any(msg.to_string());
    }
    eprintln!("{}", msg);
    std::process::exit(2);
}

pub const GENTITYNUM_BITS: u32 = 10;
pub const MAX_GENTITIES: usize = 1 << GENTITYNUM_BITS;
pub const PACKET_MASK: i64 = 31;
pub const FLOAT_INT_BITS: u32 = 13;
pub const STAT_WEAPONS: usize = 4;
pub const MAX_WEAPONS: u32 = 19;
pub const SVC_NOP: u32 = 1;
pub const SVC_GAMESTATE: u32 = 2;
pub const SVC_CONFIGSTRING: u32 = 3;
pub const SVC_BASELINE: u32 = 4;
pub const SVC_SERVERCOMMAND: u32 = 5;
pub const SVC_SNAPSHOT: u32 = 7;
pub const SVC_SETGAME: u32 = 8;
pub const SVC_MAPCHANGE: u32 = 9;
pub const SVC_EOF: u32 = 10;

pub const MAX_CTX: usize = 8192;
/// the engine's configstring count (q_shared.h); it refuses larger indexes
pub const MAX_CONFIGSTRINGS: u32 = 1700;
pub const PLANES: usize = 4;
pub const MAGIC: [u8; 4] = *b"DMZ1";
pub const MODEL_VERSION: u32 = 1;
pub const MODEL2_VERSION: u32 = 3;
/// v2 model 4: model 3 plus the items in v2::Cfg (written by default; model 3 still read)
pub const MODEL4_VERSION: u32 = 4;
/// v2 model 5: model 4, with fixed bits for any prediction whose float arithmetic gives NaN
/// (written by default; models 3 and 4 still read)
pub const MODEL5_VERSION: u32 = 5;

/* ------------------------------------------------------------------ small helpers */

pub fn rd32(p: &[u8]) -> u32 {
    u32::from_le_bytes([p[0], p[1], p[2], p[3]])
}
pub fn rd64(p: &[u8]) -> u64 {
    rd32(p) as u64 | (rd32(&p[4..]) as u64) << 32
}
pub fn put_u32(b: &mut Vec<u8>, v: u32) {
    b.extend_from_slice(&v.to_le_bytes());
}
pub fn put_u64(b: &mut Vec<u8>, v: u64) {
    b.extend_from_slice(&v.to_le_bytes());
}

#[inline]
pub fn maskn(n: u32) -> u32 {
    if n >= 32 {
        0xFFFF_FFFF
    } else {
        (1u32 << n) - 1
    }
}
#[inline]
pub fn zig(d: u32, n: u32) -> u32 {
    let m = maskn(n) as u64;
    if (d >> (n - 1)) != 0 {
        return ((((m + 1).wrapping_sub(d as u64)) << 1).wrapping_sub(1) & m) as u32;
    }
    (((d as u64) << 1) & m) as u32
}
#[inline]
pub fn unzig(z: u32, n: u32) -> u32 {
    let m = maskn(n) as u64;
    if z & 1 != 0 {
        return ((((z as u64 + 1) >> 1) as i64).wrapping_neg() as u64 & m) as u32;
    }
    (z >> 1) & m as u32
}
#[inline]
pub fn ford(v: u32) -> u32 {
    if v & 0x8000_0000 != 0 {
        !v
    } else {
        v | 0x8000_0000
    }
}
#[inline]
pub fn funord(o: u32) -> u32 {
    if o & 0x8000_0000 != 0 {
        o & 0x7FFF_FFFF
    } else {
        !o
    }
}
#[inline]
pub fn f32b(b: u32) -> f32 {
    f32::from_bits(b)
}
#[inline]
pub fn fbits(f: f32) -> u32 {
    f.to_bits()
}

/* ------------------------------------------------------------------ sha256 */

const SHA_K: [u32; 64] = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
];

fn sha_block(h: &mut [u32; 8], p: &[u8]) {
    let mut w = [0u32; 64];
    for i in 0..16 {
        w[i] = u32::from_be_bytes([p[4 * i], p[4 * i + 1], p[4 * i + 2], p[4 * i + 3]]);
    }
    for i in 16..64 {
        let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
        let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
    }
    let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut hh] = *h;
    for i in 0..64 {
        let t1 = hh
            .wrapping_add(e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25))
            .wrapping_add((e & f) ^ (!e & g))
            .wrapping_add(SHA_K[i])
            .wrapping_add(w[i]);
        let t2 = (a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22)).wrapping_add((a & b) ^ (a & c) ^ (b & c));
        hh = g;
        g = f;
        f = e;
        e = d.wrapping_add(t1);
        d = c;
        c = b;
        b = a;
        a = t1.wrapping_add(t2);
    }
    for (x, y) in h.iter_mut().zip([a, b, c, d, e, f, g, hh]) {
        *x = x.wrapping_add(y);
    }
}

/// Running SHA-256, for hashing output as it is produced.
#[derive(Clone)]
pub struct Sha256 {
    h: [u32; 8],
    buf: [u8; 64],
    blen: usize,
    total: u64,
}

impl Sha256 {
    pub fn new() -> Sha256 {
        Sha256 {
            h: [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19],
            buf: [0; 64],
            blen: 0,
            total: 0,
        }
    }
    pub fn update(&mut self, mut p: &[u8]) {
        self.total = self.total.wrapping_add(p.len() as u64);
        if self.blen > 0 {
            let k = (64 - self.blen).min(p.len());
            self.buf[self.blen..self.blen + k].copy_from_slice(&p[..k]);
            self.blen += k;
            p = &p[k..];
            if self.blen < 64 {
                return;
            }
            let b = self.buf;
            sha_block(&mut self.h, &b);
            self.blen = 0;
        }
        let mut chunks = p.chunks_exact(64);
        for c in &mut chunks {
            sha_block(&mut self.h, c);
        }
        let rest = chunks.remainder();
        self.buf[..rest.len()].copy_from_slice(rest);
        self.blen = rest.len();
    }
    pub fn finish(mut self) -> [u8; 32] {
        let rest = self.blen;
        let mut tail = [0u8; 128];
        tail[..rest].copy_from_slice(&self.buf[..rest]);
        tail[rest] = 0x80;
        let tl = if rest < 56 { 64 } else { 128 };
        let bits = self.total.wrapping_mul(8);
        tail[tl - 8..tl].copy_from_slice(&bits.to_be_bytes());
        for c in tail[..tl].chunks_exact(64) {
            sha_block(&mut self.h, c);
        }
        let mut out = [0u8; 32];
        for i in 0..8 {
            out[4 * i..4 * i + 4].copy_from_slice(&self.h[i].to_be_bytes());
        }
        out
    }
}

pub fn sha256(data: &[u8]) -> [u8; 32] {
    let mut s = Sha256::new();
    s.update(data);
    s.finish()
}

/* ------------------------------------------------------------------ output sink */

/// Where decoded output goes. It is hashed as it passes, so nothing needs to hold the whole
/// file: `verify` discards it, the self-check compares it with the input as it comes (and
/// stops at the first difference), and `unpack` streams it to a temporary file.
pub enum SinkTo<'a> {
    Discard,
    Compare(&'a [u8]),
    Write(&'a mut dyn std::io::Write),
}

pub struct Sink<'a> {
    sha: Sha256,
    n: u64,
    to: SinkTo<'a>,
}

impl<'a> Sink<'a> {
    pub fn new(to: SinkTo<'a>) -> Sink<'a> {
        Sink { sha: Sha256::new(), n: 0, to }
    }
    /// bytes written so far
    #[inline]
    pub fn len(&self) -> u64 {
        self.n
    }
    pub fn put(&mut self, p: &[u8]) -> Res<()> {
        match &mut self.to {
            SinkTo::Discard => {}
            SinkTo::Compare(d) => {
                let at = self.n as usize;
                if d.len() < at + p.len() || d[at..at + p.len()] != *p {
                    bail!("mismatch");
                }
            }
            SinkTo::Write(w) => {
                if w.write_all(p).is_err() {
                    bail!("cannot write the output");
                }
            }
        }
        self.sha.update(p);
        self.n += p.len() as u64;
        Ok(())
    }
    #[inline]
    pub fn put_u32(&mut self, v: u32) -> Res<()> {
        self.put(&v.to_le_bytes())
    }
    /// the SHA-256 of everything written
    pub fn digest(&self) -> [u8; 32] {
        self.sha.clone().finish()
    }
}

/* ------------------------------------------------------------------ lzma */

mod lz {
    use liblzma_sys::*;
    use std::ptr;

    /// C: buf_reserve(): capacity doubles from 256 until it covers len + extra.
    pub fn reserve_like_c(b: &mut Vec<u8>, extra: usize) -> bool {
        let need = match b.len().checked_add(extra) {
            Some(n) => n,
            None => return false,
        };
        if need <= b.capacity() {
            return true;
        }
        let mut c = if b.capacity() != 0 { b.capacity() } else { 256 };
        while c < need {
            c = match c.checked_mul(2) {
                Some(c) => c,
                None => return false,
            };
        }
        b.try_reserve_exact(c - b.len()).is_ok()
    }

    /// C: lz_encode(): raw LZMA2, preset 9e (9 with --fast), dictionary the smallest power of two
    /// covering the input (4 KiB .. 64 MiB), the given lc/pb, lp 0. False if liblzma fails or
    /// the memory cannot be had: the caller falls back, nothing exits.
    pub fn lz_encode(out: &mut Vec<u8>, p: &[u8], lc: u32, pb: u32, fast: bool) -> bool {
        unsafe {
            let mut opt: lzma_options_lzma = std::mem::zeroed();
            let preset = if fast { 9 } else { 9 | LZMA_PRESET_EXTREME };
            if lzma_lzma_preset(&mut opt, preset) != 0 {
                return false;
            }
            let mut d: u32 = 4096;
            while (d as usize) < p.len() && d < (64u32 << 20) {
                d <<= 1;
            }
            opt.dict_size = d;
            opt.lc = lc;
            opt.lp = 0;
            opt.pb = pb;
            let f = [
                lzma_filter { id: LZMA_FILTER_LZMA2, options: &mut opt as *mut _ as *mut std::ffi::c_void },
                lzma_filter { id: LZMA_VLI_UNKNOWN, options: ptr::null_mut() },
            ];
            let cap = p.len() + p.len() / 8 + 4096;
            if !reserve_like_c(out, cap) {
                return false;
            }
            let start = out.len();
            let mut pos: usize = 0;
            let r = lzma_raw_buffer_encode(
                f.as_ptr(),
                ptr::null(),
                p.as_ptr(),
                p.len(),
                out.as_mut_ptr().add(start),
                &mut pos,
                cap,
            );
            if r != LZMA_OK {
                return false;
            }
            out.set_len(start + pos);
            true
        }
    }

    /// C: lz_decode(): decodes the whole input with a 64 MiB dictionary, appending to out.
    /// Strict (unlike C): the input must be exactly one complete raw LZMA2 stream, end marker
    /// included; a cut stream or bytes after the end marker are refused.
    /// Damaged-file limit: a first pass counts the output (through a 1 MiB buffer) and fails
    /// past `max_out` bytes; the second pass decodes into a buffer of exactly that size, so
    /// memory is the real output size, never a multiple of it. Costs a second decode of what
    /// is usually a few MB.
    pub fn lz_decode(out: &mut Vec<u8>, p: &[u8], max_out: usize) -> bool {
        let n = match decoded_len(p, max_out) {
            Some(n) => n,
            None => return false,
        };
        let mut d = match LzDec::new(p) {
            Some(d) => d,
            None => return false,
        };
        d.read(out, n) && d.finish()
    }

    /// Output size of a complete raw LZMA2 stream that is the whole of p, or None if it is
    /// damaged, incomplete, followed by other bytes, or longer than max_out.
    fn decoded_len(p: &[u8], max_out: usize) -> Option<usize> {
        let mut d = LzDec::new(p)?;
        let mut scratch = vec![0u8; 1 << 20];
        let mut total = 0usize;
        unsafe {
            loop {
                d.s.next_out = scratch.as_mut_ptr();
                d.s.avail_out = scratch.len();
                let r = lzma_code(&mut d.s, LZMA_FINISH);
                total += scratch.len() - d.s.avail_out;
                if total > max_out {
                    return None;
                }
                if r == LZMA_STREAM_END {
                    return if d.s.avail_in == 0 { Some(total) } else { None };
                }
                if r != LZMA_OK {
                    return None;
                }
            }
        }
    }

    /// Streaming raw LZMA2 decoder (64 MiB dictionary) for decoding straight into several
    /// buffers of known sizes, so a damaged file never costs more than the sizes it declares.
    pub struct LzDec {
        s: lzma_stream,
        ended: bool,
    }

    impl LzDec {
        /// p must outlive the decoder (it is read through a raw pointer)
        pub fn new(p: &[u8]) -> Option<LzDec> {
            unsafe {
                let mut opt: lzma_options_lzma = std::mem::zeroed();
                opt.dict_size = 64u32 << 20;
                let f = [
                    lzma_filter { id: LZMA_FILTER_LZMA2, options: &mut opt as *mut _ as *mut std::ffi::c_void },
                    lzma_filter { id: LZMA_VLI_UNKNOWN, options: ptr::null_mut() },
                ];
                let mut s: lzma_stream = std::mem::zeroed();
                if lzma_raw_decoder(&mut s, f.as_ptr()) != LZMA_OK {
                    return None;
                }
                s.next_in = p.as_ptr();
                s.avail_in = p.len();
                Some(LzDec { s, ended: false })
            }
        }

        /// Append exactly n decoded bytes to out. False when the stream is damaged, ends
        /// first, or the memory cannot be had (a refusal, never an abort).
        pub fn read(&mut self, out: &mut Vec<u8>, n: usize) -> bool {
            self.read_inner(out, n) == Some(n)
        }

        /// Append up to max decoded bytes; fewer only where the stream ends. False when the
        /// stream is damaged or the memory cannot be had.
        pub fn read_some(&mut self, out: &mut Vec<u8>, max: usize) -> bool {
            self.read_inner(out, max).is_some()
        }

        fn read_inner(&mut self, out: &mut Vec<u8>, n: usize) -> Option<usize> {
            if n == 0 || self.ended {
                return Some(0);
            }
            if out.try_reserve_exact(n).is_err() {
                return None;
            }
            let len = out.len();
            let mut bad = false;
            unsafe {
                self.s.next_out = out.as_mut_ptr().add(len);
                self.s.avail_out = n;
                while self.s.avail_out != 0 {
                    /* liblzma returns LZMA_BUF_ERROR once no progress is possible */
                    let r = lzma_code(&mut self.s, LZMA_FINISH);
                    if r == LZMA_STREAM_END {
                        self.ended = true;
                        break;
                    }
                    if r != LZMA_OK {
                        bad = true;
                        break;
                    }
                }
                let got = n - self.s.avail_out;
                out.set_len(len + got);
                if bad {
                    None
                } else {
                    Some(got)
                }
            }
        }

        /// True when the stream ends exactly here: end marker reached, no further output,
        /// and every input byte consumed.
        pub fn finish(&mut self) -> bool {
            if !self.ended {
                let mut b = [0u8; 1];
                unsafe {
                    self.s.next_out = b.as_mut_ptr();
                    self.s.avail_out = 1;
                    let r = lzma_code(&mut self.s, LZMA_FINISH);
                    if r != LZMA_STREAM_END || self.s.avail_out != 1 {
                        return false;
                    }
                }
                self.ended = true;
            }
            self.s.avail_in == 0
        }
    }

    impl Drop for LzDec {
        fn drop(&mut self) {
            unsafe { lzma_end(&mut self.s) }
        }
    }

    /// `test --xz`: the xz -9e size of a file
    pub fn xz_size(d: &[u8]) -> usize {
        let cap = d.len() + d.len() / 2 + 65536;
        let mut x: Vec<u8> = Vec::with_capacity(cap);
        let mut pos: usize = 0;
        let r = unsafe {
            lzma_easy_buffer_encode(
                9 | LZMA_PRESET_EXTREME,
                LZMA_CHECK_CRC64,
                ptr::null(),
                d.as_ptr(),
                d.len(),
                x.as_mut_ptr(),
                &mut pos,
                cap,
            )
        };
        if r == LZMA_OK {
            pos
        } else {
            0
        }
    }
}
pub use lz::{lz_decode, lz_encode, xz_size, LzDec};

/// A decoded LZMA stream read a little at a time (the v2 byte stream), so a damaged file
/// that declares a huge stream costs time, not memory.
pub struct ByteSrc {
    lz: Option<LzDec>,
    buf: Vec<u8>,
    pos: usize,
}

impl ByteSrc {
    pub fn empty() -> ByteSrc {
        ByteSrc { lz: None, buf: Vec::new(), pos: 0 }
    }
    pub fn new(p: &[u8]) -> Option<ByteSrc> {
        Some(ByteSrc { lz: Some(LzDec::new(p)?), buf: Vec::new(), pos: 0 })
    }
    /// at least one byte buffered (Ok(false): the stream has ended)
    fn fill(&mut self) -> Res<bool> {
        if self.pos < self.buf.len() {
            return Ok(true);
        }
        let lz = match &mut self.lz {
            Some(l) => l,
            None => return Ok(false),
        };
        self.buf.clear();
        self.pos = 0;
        if !lz.read_some(&mut self.buf, 1 << 16) {
            bail!("corrupt data");
        }
        Ok(!self.buf.is_empty())
    }
    /// the next byte, or None at the end of the stream
    pub fn byte(&mut self) -> Res<Option<u8>> {
        if !self.fill()? {
            return Ok(None);
        }
        self.pos += 1;
        Ok(Some(self.buf[self.pos - 1]))
    }
    /// exactly dst.len() bytes into dst; false if the stream ends first
    pub fn take(&mut self, dst: &mut [u8]) -> Res<bool> {
        let mut i = 0;
        while i < dst.len() {
            if !self.fill()? {
                return Ok(false);
            }
            let k = (dst.len() - i).min(self.buf.len() - self.pos);
            dst[i..i + k].copy_from_slice(&self.buf[self.pos..self.pos + k]);
            self.pos += k;
            i += k;
        }
        Ok(true)
    }
    /// copy exactly n bytes to the sink; false if the stream ends first
    pub fn copy_to(&mut self, sink: &mut Sink, mut n: u64) -> Res<bool> {
        while n > 0 {
            if !self.fill()? {
                return Ok(false);
            }
            let k = (n.min((self.buf.len() - self.pos) as u64)) as usize;
            sink.put(&self.buf[self.pos..self.pos + k])?;
            self.pos += k;
            n -= k as u64;
        }
        Ok(true)
    }
    /// copy everything left to the sink, failing past `max` bytes; then the stream must end
    /// exactly (end marker, all input used)
    pub fn copy_rest(&mut self, sink: &mut Sink, max: u64) -> Res<()> {
        let mut n = 0u64;
        while self.fill()? {
            let k = self.buf.len() - self.pos;
            n += k as u64;
            if n > max {
                bail!("output larger than recorded size");
            }
            sink.put(&self.buf[self.pos..])?;
            self.pos += k;
        }
        if let Some(lz) = &mut self.lz {
            if !lz.finish() {
                bail!("corrupt data");
            }
        }
        Ok(())
    }
}

/* ------------------------------------------------------------------ bits */

/// Bit reader over one message. `d` starts at the payload and runs at least 8 bytes past
/// its end (C: the payload copy padded by 16 zero bytes after the whole file).
pub struct BReader<'a> {
    pub d: &'a [u8],
    pub n: usize,
    pub pos: usize,
}

#[inline]
fn load64(d: &[u8], i: usize) -> u64 {
    u64::from_le_bytes(d[i..i + 8].try_into().unwrap())
}

impl<'a> BReader<'a> {
    pub fn empty() -> BReader<'static> {
        BReader { d: &[], n: 0, pos: 0 }
    }
    #[inline]
    pub fn raw(&mut self, k: u32) -> Res<u32> {
        let p = self.pos;
        if p + k as usize > self.n {
            bail!("overrun");
        }
        self.pos = p + k as usize;
        Ok(((load64(self.d, p >> 3) >> (p & 7)) & ((1u64 << k) - 1)) as u32)
    }
    #[inline]
    pub fn read(&mut self, nbits: u32) -> Res<u32> {
        let nb = nbits & 7;
        let mut v = if nb != 0 { self.raw(nb)? } else { 0 };
        let dec = &cx().huff_dec;
        for i in 0..((nbits - nb) >> 3) {
            let p = self.pos;
            let e = dec[((load64(self.d, p >> 3) >> (p & 7)) & 0x7FF) as usize];
            if e == 0xFFFF_FFFF || p + (e >> 16) as usize > self.n {
                bail!("bad huffman code");
            }
            self.pos = p + (e >> 16) as usize;
            v |= (e & 0xFF) << (nb + 8 * i);
        }
        Ok(v)
    }
}

#[derive(Default)]
pub struct BWriter {
    pub out: Vec<u8>,
    pub acc: u64,
    pub nacc: u32,
}

impl BWriter {
    #[inline]
    pub fn raw(&mut self, v: u32, k: u32) {
        self.acc |= (v as u64) << self.nacc;
        self.nacc += k;
        while self.nacc >= 8 {
            self.out.push(self.acc as u8);
            self.acc >>= 8;
            self.nacc -= 8;
        }
    }
    #[inline]
    pub fn write(&mut self, nbits: u32, mut v: u32) {
        let nb = nbits & 7;
        if nb != 0 {
            self.raw(v & ((1u32 << nb) - 1), nb);
            v >>= nb;
        }
        for _ in 0..((nbits - nb) >> 3) {
            self.raw(HUFF_VAL[(v & 255) as usize], HUFF_LEN[(v & 255) as usize] as u32);
            v >>= 8;
        }
    }
    pub fn reset(&mut self) {
        self.out.clear();
        self.acc = 0;
        self.nacc = 0;
    }
}

/* ------------------------------------------------------------------ contexts */

#[allow(non_snake_case)]
pub struct Tag {
    pub lc: usize,
    pub c: Vec<[usize; 2]>,
    pub f: Vec<usize>,
    pub t: Vec<usize>,
    pub F: Vec<usize>,
    pub v: Vec<usize>,
    pub arr: usize,
    pub grp: [usize; 4],
    pub grpm: [usize; 4],
    pub grpi: [[usize; 16]; 4],
}

/// Everything C sets up once in main(): context ids (init_contexts, init_v2_contexts, in
/// that order, so the ids match), the Huffman decode table and the model fingerprints.
#[allow(non_snake_case)]
pub struct Cx {
    pub names: Vec<String>,
    pub M_SEQ: usize,
    pub M_KIND: usize,
    pub M_RAWLEN: usize,
    pub M_RAW: usize,
    pub M_TAILN: usize,
    pub M_TAIL: usize,
    pub M_TRAILER: usize,
    pub m_ack: usize,
    pub m_cmd: usize,
    pub m_game: usize,
    pub c_seq: usize,
    pub c_str: usize,
    pub g_cseq: usize,
    pub g_cmd: usize,
    pub g_csi: usize,
    pub g_cs: usize,
    pub g_bnum: usize,
    pub g_client: usize,
    pub g_feed: usize,
    pub g_rmg: usize,
    pub s_time: usize,
    pub s_delta: usize,
    pub s_flags: usize,
    pub s_alen: usize,
    pub s_area: usize,
    pub s_num: usize,
    pub e_rm: usize,
    pub e_nd: usize,
    pub e_lc: usize,
    pub p_pilot: usize,
    pub e_c: Vec<[usize; 2]>,
    pub e_z: Vec<usize>,
    pub e_f: Vec<usize>,
    pub e_t: Vec<usize>,
    pub e_F: Vec<usize>,
    pub e_v: Vec<usize>,
    pub tag: [Tag; 3],
    /* v2 */
    pub e_G: Vec<usize>,
    pub e_A: Vec<usize>,
    pub TG: [Vec<usize>; 3],
    pub TA: [Vec<usize>; 3],
    pub ph_c: [[usize; 3]; 8],
    pub ph_cc: [usize; 3],
    pub ph_ci: [usize; 6],
    pub ph_cp: [usize; 3],
    pub ph_pc: [[usize; 3]; 8],
    pub ph_pcc: [usize; 3],
    /// integer (K_TRUNC) twin of each physics context
    pub trunc_tw: Vec<u16>,
    pub ent_isvel: Vec<bool>,
    pub ps_isvel: Vec<bool>,
    pub ent_posof: Vec<i32>,
    pub ps_posof: Vec<i32>,
    pub is_ea: Vec<bool>,
    /// playerstate view-angle contexts "p.A<i>" (model 4 codes them like is_ea)
    pub is_pa: Vec<bool>,
    pub huff_dec: Vec<u32>,
    pub model_fp: [u8; 8],
    pub model2_fp: [u8; 8],
    pub model4_fp: [u8; 8],
    pub model5_fp: [u8; 8],
}

struct Interner {
    names: Vec<String>,
    map: HashMap<String, usize>,
}
impl Interner {
    fn intern(&mut self, s: String) -> usize {
        if let Some(&i) = self.map.get(&s) {
            return i;
        }
        if self.names.len() == MAX_CTX {
            die("too many contexts");
        }
        let i = self.names.len();
        self.map.insert(s.clone(), i);
        self.names.push(s);
        i
    }
}

pub fn model_fp(version: u32) -> [u8; 8] {
    model_fp_named(&version.to_string())
}

/// sha256("dmz-model-<name>:" + TABLES_SHA)[..8]
pub fn model_fp_named(name: &str) -> [u8; 8] {
    let s = format!("dmz-model-{}:{}", name, TABLES_SHA);
    let h = sha256(s.as_bytes());
    h[..8].try_into().unwrap()
}

#[allow(non_snake_case)]
fn build_cx() -> Cx {
    let mut it = Interner { names: Vec::new(), map: HashMap::new() };
    let mut I = |s: &str| it.intern(s.to_string());
    /* init_contexts */
    let M_SEQ = I("M.seq");
    let M_KIND = I("M.kind");
    let M_RAWLEN = I("M.rawlen");
    let M_RAW = I("M.raw");
    let M_TAILN = I("M.tailn");
    let M_TAIL = I("M.tail");
    let M_TRAILER = I("M.trailer");
    let m_ack = I("m.ack");
    let m_cmd = I("m.cmd");
    let m_game = I("m.game");
    let c_seq = I("c.seq");
    let c_str = I("c.str");
    let g_cseq = I("g.cseq");
    let g_cmd = I("g.cmd");
    let g_csi = I("g.csi");
    let g_cs = I("g.cs");
    let g_bnum = I("g.bnum");
    let g_client = I("g.client");
    let g_feed = I("g.feed");
    let g_rmg = I("g.rmg");
    let s_time = I("s.time");
    let s_delta = I("s.delta");
    let s_flags = I("s.flags");
    let s_alen = I("s.alen");
    let s_area = I("s.area");
    let s_num = I("s.num");
    let e_rm = I("e.rm");
    let e_nd = I("e.nd");
    let e_lc = I("e.lc");
    let p_pilot = I("p.pilot");
    let (mut e_c, mut e_z, mut e_f, mut e_t, mut e_F, mut e_v) = (vec![], vec![], vec![], vec![], vec![], vec![]);
    for i in 0..ENT_COUNT {
        let c0 = I(&format!("e.c{}.0", i));
        let c1 = I(&format!("e.c{}.1", i));
        e_c.push([c0, c1]);
        e_z.push(I(&format!("e.z{}", i)));
        e_f.push(I(&format!("e.f{}", i)));
        e_t.push(I(&format!("e.t{}", i)));
        e_F.push(I(&format!("e.F{}", i)));
        e_v.push(I(&format!("e.v{}", i)));
    }
    let tags = ['p', 'q', 'v'];
    let grpn = ["st", "pe", "am", "pw"];
    let counts = [PLAYER_COUNT, PILOT_COUNT, VEHICLE_COUNT];
    let mut mk_tag = |t: usize| -> Tag {
        let c = tags[t];
        let lc = I(&format!("{}.lc", c));
        let (mut cc, mut f, mut tt, mut F, mut v) = (vec![], vec![], vec![], vec![], vec![]);
        for i in 0..counts[t] {
            let c0 = I(&format!("{}.c{}.0", c, i));
            let c1 = I(&format!("{}.c{}.1", c, i));
            cc.push([c0, c1]);
            f.push(I(&format!("{}.f{}", c, i)));
            tt.push(I(&format!("{}.t{}", c, i)));
            F.push(I(&format!("{}.F{}", c, i)));
            v.push(I(&format!("{}.v{}", c, i)));
        }
        let arr = I(&format!("{}.arr", c));
        let mut grp = [0; 4];
        let mut grpm = [0; 4];
        let mut grpi = [[0; 16]; 4];
        for g in 0..4 {
            grp[g] = I(&format!("{}.{}", c, grpn[g]));
            grpm[g] = I(&format!("{}.{}m", c, grpn[g]));
            for i in 0..16 {
                grpi[g][i] = I(&format!("{}.{}{}", c, grpn[g], i));
            }
        }
        Tag { lc, c: cc, f, t: tt, F, v, arr, grp, grpm, grpi }
    };
    let tag = [mk_tag(0), mk_tag(1), mk_tag(2)];
    /* init_v2_contexts */
    let (mut e_G, mut e_A) = (vec![], vec![]);
    for i in 0..ENT_COUNT {
        e_G.push(I(&format!("e.G{}", i)));
        e_A.push(I(&format!("e.A{}", i)));
    }
    let mut TG: [Vec<usize>; 3] = Default::default();
    let mut TA: [Vec<usize>; 3] = Default::default();
    for t in 0..3 {
        for i in 0..counts[t] {
            TG[t].push(I(&format!("{}.G{}", tags[t], i)));
            TA[t].push(I(&format!("{}.A{}", tags[t], i)));
        }
    }
    let cn = ["v1", "v2", "vx", "vy", "vz", "px", "py", "pz"];
    let gat = ['g', 'a', 't'];
    let mut ph_c = [[0usize; 3]; 8];
    for a in 0..8 {
        for r in 0..3 {
            ph_c[a][r] = I(&format!("e.F{}.{}", cn[a], gat[r]));
        }
    }
    let mut ph_cc = [0usize; 3];
    for r in 0..3 {
        ph_cc[r] = I(&format!("e.Fvc.{}", gat[r]));
    }
    let ci = ["e.Fi.x", "e.Fi.y", "e.Fi.z", "e.Fo2.x", "e.Fo2.y", "e.Fo2.z"];
    let mut ph_ci = [0usize; 6];
    for a in 0..6 {
        ph_ci[a] = I(ci[a]);
    }
    let ph_cp = [I("p.Ffol.x"), I("p.Ffol.y"), I("p.Ffol.z")];
    /* model 4 (appended after every model-3 name, so model-3 ids never move): the
    playerstate's own physics contexts, and an integer twin of every physics context */
    let mut ph_pc = [[0usize; 3]; 8];
    for a in 0..8 {
        for r in 0..3 {
            ph_pc[a][r] = I(&format!("p.F{}.{}", cn[a], gat[r]));
        }
    }
    let mut ph_pcc = [0usize; 3];
    for r in 0..3 {
        ph_pcc[r] = I(&format!("p.Fvc.{}", gat[r]));
    }
    let mut twins: Vec<(usize, usize)> = Vec::new();
    for (pre, set, cc) in [("e", &ph_c, &ph_cc), ("p", &ph_pc, &ph_pcc)] {
        for a in 0..8 {
            for r in 0..3 {
                twins.push((set[a][r], I(&format!("{}.T{}.{}", pre, cn[a], gat[r]))));
            }
        }
        for r in 0..3 {
            twins.push((cc[r], I(&format!("{}.Tvc.{}", pre, gat[r]))));
        }
    }
    drop(I);
    let mut trunc_tw = vec![0u16; MAX_CTX];
    for &(f, t) in &twins {
        trunc_tw[f] = t as u16;
    }
    let mut ent_isvel = vec![false; ENT_COUNT];
    let mut ps_isvel = vec![false; PS_NAME_COUNT];
    let mut ent_posof = vec![-1i32; ENT_COUNT];
    let mut ps_posof = vec![-1i32; PS_NAME_COUNT];
    for i in 0..ENT_COUNT {
        if ENT_EXTRAP[i] >= 0 {
            ent_isvel[ENT_EXTRAP[i] as usize] = true;
            ent_posof[ENT_EXTRAP[i] as usize] = i as i32;
        }
    }
    for i in 0..PS_NAME_COUNT {
        if PS_EXTRAP[i] >= 0 {
            ps_isvel[PS_EXTRAP[i] as usize] = true;
            ps_posof[PS_EXTRAP[i] as usize] = i as i32;
        }
    }
    let names = it.names;
    /* entity angle-step contexts: "e.A<i>" (model_reset) */
    let mut is_ea = vec![false; MAX_CTX];
    for (c, n) in names.iter().enumerate() {
        let b = n.as_bytes();
        is_ea[c] = b.len() >= 4 && b[0] == b'e' && b[1] == b'.' && b[2] == b'A' && b[3].is_ascii_digit();
    }
    let mut is_pa = vec![false; MAX_CTX];
    for (c, n) in names.iter().enumerate() {
        let b = n.as_bytes();
        is_pa[c] = b.len() >= 4 && b[0] == b'p' && b[1] == b'.' && b[2] == b'A' && b[3].is_ascii_digit();
    }
    /* init_huff */
    let mut huff_dec = vec![0xFFFF_FFFFu32; 2048];
    for s in 0..256usize {
        let len = HUFF_LEN[s] as u32;
        assert!(len <= 11);
        for hi in 0..(1u32 << (11 - len)) {
            huff_dec[(HUFF_VAL[s] | hi << len) as usize] = s as u32 | len << 16;
        }
    }
    Cx {
        names,
        M_SEQ,
        M_KIND,
        M_RAWLEN,
        M_RAW,
        M_TAILN,
        M_TAIL,
        M_TRAILER,
        m_ack,
        m_cmd,
        m_game,
        c_seq,
        c_str,
        g_cseq,
        g_cmd,
        g_csi,
        g_cs,
        g_bnum,
        g_client,
        g_feed,
        g_rmg,
        s_time,
        s_delta,
        s_flags,
        s_alen,
        s_area,
        s_num,
        e_rm,
        e_nd,
        e_lc,
        p_pilot,
        e_c,
        e_z,
        e_f,
        e_t,
        e_F,
        e_v,
        tag,
        e_G,
        e_A,
        TG,
        TA,
        ph_c,
        ph_cc,
        ph_ci,
        ph_cp,
        ph_pc,
        ph_pcc,
        trunc_tw,
        ent_isvel,
        ps_isvel,
        ent_posof,
        ps_posof,
        is_ea,
        is_pa,
        huff_dec,
        model_fp: model_fp(MODEL_VERSION),
        model2_fp: model_fp(MODEL2_VERSION),
        model4_fp: model_fp(MODEL4_VERSION),
        model5_fp: model_fp(MODEL5_VERSION),
    }
}

static CX: OnceLock<Cx> = OnceLock::new();
pub fn cx() -> &'static Cx {
    CX.get_or_init(build_cx)
}

/* ------------------------------------------------------------------ parse state types */

#[derive(Clone, Copy, Default, PartialEq, Debug)]
pub struct Slot {
    pub v: u32,
    pub has: u32,
}
impl Slot {
    pub const fn set(v: u32) -> Slot {
        Slot { v, has: 1 }
    }
}

#[derive(Clone, Copy, Default, Debug)]
pub struct Snap {
    pub valid: i32,
    pub message_num: i64,
    pub vehnum: u32,
}

/// Packing stats (C: stats_t)
#[derive(Default, Clone, Copy)]
pub struct Stats {
    pub parsed: i32,
    pub raw: i32,
    pub tail_bytes: i64,
}

/// The input copy padded by 16 zero bytes, so the bit reader can load 8 bytes anywhere
/// in a message (C: pad).
pub fn padded(data: &[u8]) -> Vec<u8> {
    let mut pad = Vec::with_capacity(data.len() + 16);
    pad.extend_from_slice(data);
    pad.extend_from_slice(&[0u8; 16]);
    pad
}
