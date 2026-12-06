//! dmpack: lossless repacker for Jedi Academy dm_26 demos (Rust port of dmpack.c + dmz2.h).
//!
//!   dmpack pack   [--v1|--v2|--exhaustive] [--fast] in.dm_26 out.dmz
//!   dmpack unpack in.dmz   out.dm_26
//!   dmpack test   [--v1|--v2|--exhaustive] [--fast] [--xz] demo.dm_26 ...   (round trip in memory + size table)
//!   dmpack pack-dir   [--v1|--v2|--exhaustive] [--fast] [--overwrite|--skip-existing] [--jobs N] IN OUT
//!                     (*.dm_26 to OUT/<same path>.dmz; an existing output fails that file
//!                     unless --overwrite replaces it or --skip-existing skips it)
//!   dmpack unpack-dir [--overwrite|--skip-existing] [--jobs N] IN OUT  (*.dmz to OUT/<same path>.dm_26)
//!   dmpack verify [--jobs N] file.dmz|folder ...    (decode + hash check, writes nothing)
//!
//! pack keeps the smaller of v2 and v1 streams (both verified). On files over 2 MB, v1 is
//! built only when a 1 MB prefix trial says it can win (--exhaustive: always). --v2 keeps v2
//! whenever it round-trips (the C program's choice). New v2 files are model 5; model 3 and 4
//! files still decode.
//! Outputs are written atomically (temporary file in the same folder, then renamed).
//!
//! This port is the reference. Container modes 0 and 1 and v2 model 3 are identical to the
//! C program's (frozen at model 3; DMPACK_WRITE_MODEL=3 writes model 3 for parity tests);
//! v2 models 4 and 5 exist only here. Exit status: 0 success, 2 refusal,
//! 1 when `test` found a file that does not round-trip. A panic never escapes: it is caught
//! and becomes exit 2 (or, inside `pack`, a failed round trip that falls back).
//!
//! Test builds: `--features force-v1` exercises the v1 fallback (C: -DDMPACK_FORCE_V1);
//! `--features force-raw` (implies force-v1) exercises the raw fallback.

mod common;
#[allow(clippy::all)]
mod dm26_tables;
mod v1;
mod v2;

use common::*;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::path::{Path, PathBuf};
use std::time::Instant;

struct DirFlags {
    /// replace outputs that already exist
    overwrite: bool,
    /// leave outputs that already exist and count them as skipped (resuming a run)
    skip_existing: bool,
}

struct Opts {
    fast: bool,
    v1: bool,
    v2: bool,
    /// build v1 for every file (no prefix trial)
    exhaustive: bool,
}

/// Window trial for model 4 item 1 (it replaced a 1 MB prefix trial): on files over
/// 2 x V1_TRIAL bytes, the full v1 container is built only when v1 on one of three V1_TRIAL
/// windows (at 0, 1/2 and 3/4 of the file, whole records), scaled to the file's size, comes
/// within V1_CUT_PCT % of the full v2 result. Measured on the large test demos: the scaled
/// estimate is within about 10% of the real v1 size; the demos where v1 loses sit at 1.35 and
/// above, RING (v1 wins at 0.66) shows 0.26 in its middle window, and a demo spliced from an
/// ordinary start and v1-friendly content is caught by the later windows. Comparing against
/// the full v2 (already built) also avoids the old prefix trial's miss: a v2 prefix lacks the
/// spec-info key that arrives at intermission. `--exhaustive` always builds both.
const V1_TRIAL: usize = 1 << 20;
const V1_CUT_PCT: u64 = 125;

/// one full v1 attempt on a large file at a time in pack-dir (its LZMA encoder alone can
/// take ~700 MB)
static V1_BIG: std::sync::Mutex<()> = std::sync::Mutex::new(());

/// Largest original (and input) size accepted: 16 GiB. A header claiming more is refused
/// before anything is allocated; a pack input over it is refused before it is read.
const MAX_ORIGINAL: u64 = 1 << 34;

/// C: decode_container(), with the output streamed into a sink (hashed as it passes) instead
/// of held in memory. Err carries the reason. The caller keeps nothing it was given unless
/// this returns Ok: the size and SHA-256 are checked at the end.
fn decode_container(blob: &[u8], out: &mut Sink) -> Result<(), &'static str> {
    if blob.len() < 45 || blob[..4] != MAGIC {
        return Err("not a DMZ1 file");
    }
    let mode = blob[4];
    let size = rd64(&blob[5..]);
    let digest = &blob[13..45];
    if size > MAX_ORIGINAL {
        return Err("unreasonable original size");
    }
    match mode {
        1 => decode_raw(&blob[45..], size, out)?,
        0 => v1::decode_mode0(blob, size, out)?,
        2 => v2::decode_body2(blob, size, out)?,
        _ => return Err("unknown mode"),
    }
    if out.len() != size || out.digest()[..] != digest[..] {
        return Err("unpacked data does not match the stored hash");
    }
    Ok(())
}

/// mode 1: the whole file as one LZMA stream, streamed in 1 MiB pieces; it may never
/// exceed the recorded size, and must end exactly
fn decode_raw(p: &[u8], size: u64, out: &mut Sink) -> Result<(), &'static str> {
    let mut lz = LzDec::new(p).ok_or("corrupt data")?;
    let mut buf = Vec::new();
    loop {
        buf.clear();
        if !lz.read_some(&mut buf, 1 << 20) {
            return Err("corrupt data");
        }
        if buf.is_empty() {
            break;
        }
        if out.len() + buf.len() as u64 > size {
            return Err("output larger than recorded size");
        }
        out.put(&buf).map_err(|f| f.0)?;
    }
    if !lz.finish() {
        return Err("corrupt data");
    }
    Ok(())
}

/// decode_container with any panic turned into a refusal
fn decode_safe(blob: &[u8], out: &mut Sink) -> Result<(), &'static str> {
    match catch_unwind(AssertUnwindSafe(|| decode_container(blob, out))) {
        Ok(r) => r,
        Err(_) => Err("internal error while decoding"),
    }
}

/// decode a packed result and compare it with the input as it comes (no second copy)
fn self_check(out: &[u8], data: &[u8]) -> Result<(), &'static str> {
    let mut sink = Sink::new(SinkTo::Compare(data));
    decode_safe(out, &mut sink)?;
    if sink.len() != data.len() as u64 {
        return Err("mismatch");
    }
    Ok(())
}

/// v2 (arithmetic coded) container, verified by decoding it. st gets the parse counts
/// whenever encoding finished, even if the check then fails (as in C).
fn try_v2(data: &[u8], o: &Opts, st: &mut Stats) -> Result<Vec<u8>, &'static str> {
    let enc = catch_unwind(AssertUnwindSafe(|| {
        let mut tmp = Vec::new();
        let mut s = Stats::default();
        v2::encode_container2(&mut tmp, data, &mut s, o.fast).map(|_| (tmp, s))
    }));
    let r = match enc {
        Ok(Ok((tmp, s))) => {
            *st = s;
            self_check(&tmp, data).map(|_| tmp)
        }
        Ok(Err(f)) => Err(f.0),
        Err(_) => Err("internal error while encoding"),
    };
    #[cfg(feature = "force-v1")] /* test build: exercise the v1 fallback */
    let r = r.and(Err("forced"));
    r
}

/// v1 streams container, verified by decoding it (st as for try_v2)
fn try_v1(data: &[u8], o: &Opts, st: &mut Stats) -> Result<Vec<u8>, &'static str> {
    let _big = if data.len() > 2 * V1_TRIAL && IN_BATCH.with(|b| b.get()) {
        Some(V1_BIG.lock().unwrap_or_else(|e| e.into_inner()))
    } else {
        None
    };
    let enc = catch_unwind(AssertUnwindSafe(|| {
        let mut s = Stats::default();
        let streams = v1::pack_streams(data, &mut s);
        let mut tmp = Vec::new();
        let ok = v1::encode_container(&mut tmp, &streams, data, o.fast);
        (tmp, s, ok)
    }));
    let r = match enc {
        Ok((_, s, false)) => {
            *st = s;
            Err("lzma encode failed")
        }
        Ok((tmp, s, true)) => {
            *st = s;
            self_check(&tmp, data).map(|_| tmp)
        }
        Err(_) => Err("internal error while encoding"),
    };
    #[cfg(feature = "force-raw")] /* test build: exercise the whole-file fallback */
    let r = r.and(Err("forced"));
    r
}

/// Could v1 streams beat a v2 result of v2len bytes on this file? Small files: always worth
/// trying. Large files: the window trial (V1_TRIAL); any failure in the trial says yes.
fn v1_may_win(data: &[u8], v2len: usize, o: &Opts) -> bool {
    if o.exhaustive || data.len() <= 2 * V1_TRIAL {
        return true;
    }
    let r = catch_unwind(AssertUnwindSafe(|| {
        let mut best = u64::MAX;
        for frac in [0usize, 2, 3] {
            let w = record_window(data, data.len() / 4 * frac, V1_TRIAL);
            if w.is_empty() {
                continue;
            }
            let mut s = Stats::default();
            let streams = v1::pack_streams(w, &mut s);
            let mut b = Vec::new();
            if !v1::encode_container(&mut b, &streams, w, o.fast) {
                return None;
            }
            best = best.min(b.len() as u64 * data.len() as u64 / w.len() as u64);
        }
        Some(best * 100 < v2len as u64 * V1_CUT_PCT)
    }));
    !matches!(r, Ok(Some(false)))
}

/// About n bytes of whole demo records, starting at the first record at or after `from`.
fn record_window(data: &[u8], from: usize, n: usize) -> &[u8] {
    let mut pos = 0usize;
    let mut start = None;
    while pos + 8 <= data.len() {
        let ln = rd32(&data[pos + 4..]) as i32;
        if ln < 0 || pos + 8 + ln as usize > data.len() {
            break;
        }
        if start.is_none() && pos >= from {
            start = Some(pos);
        }
        pos += 8 + ln as usize;
        if let Some(s) = start {
            if pos - s >= n {
                return &data[s..pos];
            }
        }
    }
    match start {
        Some(s) => &data[s..pos],
        None => &[],
    }
}

/// Pack with self-check. Default (model 4 item 1): v2, and also v1 streams where v1_may_win,
/// both verified, the smaller kept (a few demos code far better as streams). --v2 keeps v2
/// whenever it round-trips; --v1 never tries v2; --exhaustive builds v1 for every file.
/// Fallback order whatever the flags: v2, v1 streams, raw LZMA. Every result is decoded and
/// compared with the input before it is returned; Err if even raw fails.
fn pack(out: &mut Vec<u8>, data: &[u8], st: &mut Stats, o: &Opts) -> Result<&'static str, String> {
    if !o.v1 {
        match try_v2(data, o, st) {
            Ok(tmp) => {
                if !o.v2 && v1_may_win(data, tmp.len(), o) {
                    let mut s1 = Stats::default();
                    if let Ok(t1) = try_v1(data, o, &mut s1) {
                        if t1.len() < tmp.len() {
                            *out = t1;
                            *st = s1;
                            return Ok("streams");
                        }
                    }
                }
                *out = tmp;
                return Ok("v2");
            }
            Err(e) => eprintln!("v2 round trip failed ({}); trying v1 streams", e),
        }
    }
    match try_v1(data, o, st) {
        Ok(tmp) => {
            *out = tmp;
            return Ok("streams");
        }
        Err(e) => eprintln!("structured round trip failed ({}); storing raw", e),
    }
    let h = sha256(data);
    out.clear();
    out.extend_from_slice(&MAGIC);
    out.push(1);
    put_u64(out, data.len() as u64);
    out.extend_from_slice(&h);
    if !lz_encode(out, data, 3, 2, o.fast) {
        return Err("raw LZMA encoding failed".to_string());
    }
    /* the last resort is checked like the others: nothing is written unless it decodes */
    self_check(out, data).map_err(|e| format!("raw round trip failed ({})", e))?;
    Ok("raw")
}

/* ------------------------------------------------------------------ cli */

/// 64-bit file input. Unlike C, a pipe, device or directory is refused
/// rather than read as 0 bytes, and so is a file over 16 GiB.
fn read_input(path: &Path) -> Result<Vec<u8>, String> {
    match std::fs::metadata(path) {
        Ok(m) if m.is_file() && m.len() > MAX_ORIGINAL => {
            return Err(format!("cannot open {}: larger than 16 GiB", path.display()))
        }
        Ok(m) if m.is_file() => {}
        Ok(_) => return Err(format!("cannot open {}: not a regular file", path.display())),
        Err(_) => return Err(format!("cannot open {}", path.display())),
    }
    std::fs::read(path).map_err(|_| format!("cannot open {}", path.display()))
}

/// Atomic output: the data goes to a temporary file in the same folder (created exclusively),
/// which is synced and then renamed over the destination, so a reader never sees a partial
/// file and a failed run never leaves one. With `replace` false, a destination that appeared
/// meanwhile is left alone and the write fails (checked just before the rename).
struct AtomicOut {
    tmp: PathBuf,
    dst: PathBuf,
    f: Option<std::io::BufWriter<std::fs::File>>,
    replace: bool,
}

impl AtomicOut {
    fn create(dst: &Path, replace: bool) -> Result<AtomicOut, String> {
        use std::sync::atomic::{AtomicUsize, Ordering};
        static SEQ: AtomicUsize = AtomicUsize::new(0);
        let err = || format!("cannot write {}", dst.display());
        let name = dst.file_name().ok_or_else(err)?;
        let mut tn = std::ffi::OsString::from(".");
        tn.push(name);
        tn.push(format!(".tmp-{}-{}", std::process::id(), SEQ.fetch_add(1, Ordering::Relaxed)));
        let tmp = dst.with_file_name(tn);
        let f = std::fs::OpenOptions::new().write(true).create_new(true).open(&tmp).map_err(|_| err())?;
        Ok(AtomicOut { tmp, dst: dst.to_path_buf(), f: Some(std::io::BufWriter::with_capacity(1 << 20, f)), replace })
    }
    fn writer(&mut self) -> &mut dyn std::io::Write {
        self.f.as_mut().expect("open until commit")
    }
    fn commit(mut self) -> Result<(), String> {
        let f = self.f.take().expect("open until commit");
        let r = (|| -> std::io::Result<()> {
            let f = f.into_inner().map_err(|e| e.into_error())?;
            f.sync_all()?;
            drop(f);
            if !self.replace && std::fs::symlink_metadata(&self.dst).is_ok() {
                return Err(std::io::Error::from(std::io::ErrorKind::AlreadyExists));
            }
            std::fs::rename(&self.tmp, &self.dst)
        })();
        match r {
            Ok(()) => {
                self.tmp = PathBuf::new(); /* renamed: nothing for drop to remove */
                Ok(())
            }
            Err(e) if e.kind() == std::io::ErrorKind::AlreadyExists => {
                Err(format!("{}: already exists (--overwrite replaces it)", self.dst.display()))
            }
            Err(_) => Err(format!("cannot write {}", self.dst.display())),
        }
    }
}

impl Drop for AtomicOut {
    /// a temporary file this run created and did not rename is removed
    fn drop(&mut self) {
        self.f = None;
        if !self.tmp.as_os_str().is_empty() {
            let _ = std::fs::remove_file(&self.tmp);
        }
    }
}

fn write_atomic(path: &Path, p: &[u8], replace: bool) -> Result<(), String> {
    let mut o = AtomicOut::create(path, replace)?;
    o.writer().write_all(p).map_err(|_| format!("cannot write {}", path.display()))?;
    o.commit()
}

/// unpack one archive to dst: decoded straight into a temporary file, renamed into place
/// only after the size and hash check. Returns the output size.
fn unpack_to(blob: &[u8], dst: &Path, replace: bool) -> Result<u64, String> {
    let mut o = AtomicOut::create(dst, replace)?;
    let n = {
        let mut sink = Sink::new(SinkTo::Write(o.writer()));
        decode_safe(blob, &mut sink).map_err(|e| e.to_string())?;
        sink.len()
    };
    o.commit()?;
    Ok(n)
}

fn read_file(path: &std::ffi::OsStr) -> Vec<u8> {
    read_input(Path::new(path)).unwrap_or_else(|e| die(&e))
}

fn write_file(path: &std::ffi::OsStr, p: &[u8]) {
    if let Err(e) = write_atomic(Path::new(path), p, true) {
        die(&e);
    }
}

/* ------------------------------------------------------------------ folders */

/// Every file under root whose name ends in ext (case-insensitive), as paths relative to
/// root, sorted. Links and junctions are not followed; each one is returned in the second
/// list so the caller reports it instead of silently leaving its content out. Any folder or
/// entry that cannot be read fails the whole walk.
fn walk(root: &Path, ext: &str) -> Result<(Vec<PathBuf>, Vec<PathBuf>), String> {
    let mut out = Vec::new();
    let mut links = Vec::new();
    let mut stack = vec![PathBuf::new()];
    while let Some(rel) = stack.pop() {
        let dir = root.join(&rel);
        let rd = std::fs::read_dir(&dir).map_err(|_| format!("cannot read folder {}", dir.display()))?;
        for e in rd {
            let e = e.map_err(|_| format!("cannot read folder {}", dir.display()))?;
            let r = rel.join(e.file_name());
            let ft = e.file_type().map_err(|_| format!("cannot read {}", root.join(&r).display()))?;
            if ft.is_symlink() {
                links.push(r);
            } else if ft.is_dir() {
                stack.push(r);
            } else if ft.is_file() && e.file_name().to_string_lossy().to_ascii_lowercase().ends_with(ext) {
                out.push(r);
            }
        }
    }
    out.sort();
    links.sort();
    Ok((out, links))
}

/// The output path for rel: its name with the last `ext` (".dm_26" / ".dmz", any case)
/// replaced by `newext` (".dmz" / ".dm_26"), in the mirrored folder. ".dm_26" becomes ".dmz"
/// and "x.dm_26.dm_26" becomes "x.dm_26.dmz". Names that are not valid Unicode are refused.
fn dest_name(rel: &Path, ext: &str, newext: &str) -> Result<PathBuf, String> {
    let name = rel
        .file_name()
        .and_then(|n| n.to_str())
        .ok_or_else(|| format!("{}: file name is not valid Unicode", rel.display()))?;
    let stem = &name[..name.len() - ext.len()]; /* ext is ASCII and matched case-insensitively */
    Ok(rel.with_file_name(format!("{}{}", stem, newext)))
}

/// physical memory available now, in bytes (None when unknown)
#[cfg(windows)]
fn avail_memory() -> Option<u64> {
    #[repr(C)]
    struct MemStatus {
        len: u32,
        load: u32,
        total_phys: u64,
        avail_phys: u64,
        total_page: u64,
        avail_page: u64,
        total_virt: u64,
        avail_virt: u64,
        avail_ext: u64,
    }
    #[link(name = "kernel32")]
    extern "system" {
        fn GlobalMemoryStatusEx(p: *mut MemStatus) -> i32;
    }
    let mut m = MemStatus {
        len: std::mem::size_of::<MemStatus>() as u32,
        load: 0,
        total_phys: 0,
        avail_phys: 0,
        total_page: 0,
        avail_page: 0,
        total_virt: 0,
        avail_virt: 0,
        avail_ext: 0,
    };
    // SAFETY: m is a correctly sized MEMORYSTATUSEX with dwLength set
    if unsafe { GlobalMemoryStatusEx(&mut m) } != 0 {
        Some(m.avail_phys)
    } else {
        None
    }
}
/// macOS: half the physical memory (sysctl hw.memsize); the free figure is not one number
#[cfg(target_os = "macos")]
fn avail_memory() -> Option<u64> {
    extern "C" {
        fn sysctlbyname(name: *const u8, old: *mut u64, oldlen: *mut usize, new: *const u8, newlen: usize) -> i32;
    }
    let mut v: u64 = 0;
    let mut n = std::mem::size_of::<u64>();
    // SAFETY: a NUL-terminated name and an 8-byte output buffer whose size is passed
    let r = unsafe { sysctlbyname(b"hw.memsize\0".as_ptr(), &mut v, &mut n, std::ptr::null(), 0) };
    if r == 0 && n == 8 {
        Some(v / 2)
    } else {
        None
    }
}
#[cfg(not(any(windows, target_os = "macos")))]
fn avail_memory() -> Option<u64> {
    let s = std::fs::read_to_string("/proc/meminfo").ok()?;
    let l = s.lines().find(|l| l.starts_with("MemAvailable:"))?;
    Some(l.split_whitespace().nth(1)?.parse::<u64>().ok()? * 1024)
}

/// worker memory budget (peak working set of a v2 pack of a 22 MB demo is ~150 MB, commit
/// ~210 MB); on top, one full v1 attempt at a time (V1_BIG), reserved as V1_MEMORY (packing
/// the 37 MB badapple demo with v1 peaks at 982 MB working set, 1.32 GB commit)
const JOB_MEMORY: u64 = 250 << 20;
const V1_MEMORY: u64 = 1536 << 20;

fn default_jobs() -> usize {
    let cores = std::thread::available_parallelism().map(|n| n.get()).unwrap_or(1);
    let by_mem = avail_memory().map(|a| (a.saturating_sub(V1_MEMORY) / JOB_MEMORY).max(1) as usize).unwrap_or(cores);
    cores.min(by_mem).max(1)
}

/// pack-dir / unpack-dir: every input file to the mirrored output path, `jobs` at a time.
/// Every output path is worked out first: two inputs that would write the same output
/// (compared without case, as Windows and macOS do) refuse the whole run before anything is
/// written, and an output that already exists fails that file unless `overwrite`. A link
/// found in the input folder is reported as a failure (not followed). A file that fails is
/// reported and the rest carry on; exit 2 if any failed.
fn run_dir(unpack: bool, inp: &Path, outp: &Path, jobs: usize, o: &Opts, fl: &DirFlags) -> i32 {
    let overwrite = fl.overwrite;
    use std::io::Write;
    use std::sync::atomic::{AtomicUsize, Ordering};
    use std::sync::Mutex;
    let (ext, newext) = if unpack { (".dmz", ".dm_26") } else { (".dm_26", ".dmz") };
    let (files, links) = match walk(inp, ext) {
        Ok(f) => f,
        Err(e) => die(&e),
    };
    let mut plan: Vec<(PathBuf, PathBuf)> = Vec::with_capacity(files.len());
    let mut seen: std::collections::HashMap<String, PathBuf> = std::collections::HashMap::new();
    let mut clash = Vec::new();
    for rel in files {
        let dst = match dest_name(&rel, ext, newext) {
            Ok(d) => d,
            Err(e) => die(&e),
        };
        let key = dst.to_string_lossy().to_lowercase();
        if let Some(other) = seen.get(&key) {
            clash.push(format!("{} and {} would both write {}", other.display(), rel.display(), dst.display()));
        } else {
            seen.insert(key, rel.clone());
        }
        plan.push((rel, dst));
    }
    if !clash.is_empty() {
        for c in &clash {
            eprintln!("{}", c);
        }
        die("output names collide; nothing was written");
    }
    let jobs = jobs.clamp(1, plan.len().max(1));
    let next = AtomicUsize::new(0);
    let tot = Mutex::new((0usize, 0usize, 0u64, 0u64, 0usize)); /* ok, failed, bytes in, bytes out, skipped */
    for l in &links {
        println!("FAIL {}: link or junction, not followed", inp.join(l).display());
    }
    tot.lock().unwrap().1 += links.len();
    let t0 = Instant::now();
    let work = |rel: &Path, dstrel: &Path| -> Result<(usize, usize, &'static str), String> {
        let src = inp.join(rel);
        let dst = outp.join(dstrel);
        let exists = |p: &Path| std::fs::symlink_metadata(p).is_ok();
        if !overwrite && exists(&dst) {
            if fl.skip_existing {
                return Ok((0, 0, "skipped: output exists"));
            }
            return Err(format!("{}: already exists (--overwrite replaces it, --skip-existing skips it)", dst.display()));
        }
        let d = read_input(&src)?;
        if let Some(p) = dst.parent() {
            std::fs::create_dir_all(p).map_err(|_| format!("cannot create folder {}", p.display()))?;
        }
        if unpack {
            let m = unpack_to(&d, &dst, overwrite).map_err(|e| format!("{}: {}", src.display(), e))?;
            return Ok((d.len(), m as usize, "hash ok"));
        }
        let mut out = Vec::new();
        let mut st = Stats::default();
        let mode = pack(&mut out, &d, &mut st, o).map_err(|e| format!("{}: {}", src.display(), e))?;
        write_atomic(&dst, &out, overwrite)?;
        Ok((d.len(), out.len(), mode))
    };
    std::thread::scope(|sc| {
        for _ in 0..jobs {
            sc.spawn(|| loop {
                IN_BATCH.with(|b| b.set(true));
                let i = next.fetch_add(1, Ordering::Relaxed);
                if i >= plan.len() {
                    break;
                }
                let (rel, dstrel) = &plan[i];
                let r = match catch_unwind(AssertUnwindSafe(|| work(rel, dstrel))) {
                    Ok(r) => r,
                    Err(p) => Err(format!(
                        "{}: {}",
                        rel.display(),
                        p.downcast_ref::<String>().map(|s| s.as_str()).unwrap_or("internal error")
                    )),
                };
                let mut t = tot.lock().unwrap_or_else(|e| e.into_inner());
                let line = match &r {
                    Ok((_, _, mode)) if mode.starts_with("skipped") => {
                        t.4 += 1;
                        format!("skip {}  ({})", rel.display(), mode)
                    }
                    Ok((n, m, mode)) => {
                        t.0 += 1;
                        t.2 += *n as u64;
                        t.3 += *m as u64;
                        format!("ok   {} -> {} bytes {}  {}", n, m, mode, rel.display())
                    }
                    Err(e) => {
                        t.1 += 1;
                        format!("FAIL {}", e)
                    }
                };
                let so = std::io::stdout();
                let mut lk = so.lock();
                let _ = writeln!(lk, "{}", line);
                let _ = lk.flush();
            });
        }
    });
    let t = tot.into_inner().unwrap_or_else(|e| e.into_inner());
    println!(
        "{}: {} files, {} failed, {} skipped, {} -> {} bytes, {} jobs, {:.1}s",
        if unpack { "unpack-dir" } else { "pack-dir" },
        t.0 + t.1 + t.4,
        t.1,
        t.4,
        t.2,
        t.3,
        jobs,
        t0.elapsed().as_secs_f64()
    );
    if t.1 != 0 {
        2
    } else {
        0
    }
}

/// verify: decode each file and check its hash, writing nothing; exit 2 if any fails. A
/// folder argument means every *.dmz under it (links reported as failures, not followed).
/// `jobs` files at a time.
fn run_verify(args: &[std::ffi::OsString], jobs: usize) -> i32 {
    use std::io::Write;
    use std::sync::atomic::{AtomicUsize, Ordering};
    use std::sync::Mutex;
    let mut files: Vec<PathBuf> = Vec::new();
    let mut bad = 0usize;
    for a in args {
        let p = PathBuf::from(a);
        if p.is_dir() {
            let (f, links) = walk(&p, ".dmz").unwrap_or_else(|e| die(&e));
            for l in links {
                bad += 1;
                println!("BAD {}: link or junction, not followed", p.join(l).display());
            }
            files.extend(f.into_iter().map(|r| p.join(r)));
        } else {
            files.push(p);
        }
    }
    let total = files.len() + bad;
    let jobs = jobs.clamp(1, files.len().max(1));
    let next = AtomicUsize::new(0);
    let nbad = Mutex::new(bad);
    std::thread::scope(|sc| {
        for _ in 0..jobs {
            sc.spawn(|| loop {
                let i = next.fetch_add(1, Ordering::Relaxed);
                if i >= files.len() {
                    break;
                }
                let p = &files[i];
                let r = read_input(p).and_then(|d| {
                    let mut sink = Sink::new(SinkTo::Discard);
                    decode_safe(&d, &mut sink).map(|_| (d.len(), sink.len())).map_err(|e| e.to_string())
                });
                let line = match r {
                    Ok((n, m)) => format!("OK  {} -> {} bytes, hash ok  {}", n, m, p.display()),
                    Err(e) => {
                        *nbad.lock().unwrap_or_else(|e| e.into_inner()) += 1;
                        format!("BAD {}: {}", p.display(), e)
                    }
                };
                let so = std::io::stdout();
                let mut lk = so.lock();
                let _ = writeln!(lk, "{}", line);
                let _ = lk.flush();
            });
        }
    });
    let bad = nbad.into_inner().unwrap_or_else(|e| e.into_inner());
    println!("verify: {} files, {} failed", total, bad);
    if bad != 0 {
        2
    } else {
        0
    }
}

fn pct(a: usize, n: usize) -> f64 {
    100.0 * a as f64 / (if n != 0 { n } else { 1 }) as f64
}

fn run() -> i32 {
    use std::ffi::OsString;
    use std::io::Write;
    let _ = cx();
    let mut o = Opts { fast: false, v1: false, v2: false, exhaustive: false };
    let mut fl = DirFlags { overwrite: false, skip_existing: false };
    let mut jobs = 0usize;
    let mut xz = false;
    /* options may appear anywhere; anything else starting with "--" is refused */
    let mut argv: Vec<OsString> = Vec::new();
    let mut args = std::env::args_os().enumerate();
    while let Some((i, a)) = args.next() {
        let s = a.to_string_lossy();
        if i == 0 || !s.starts_with("--") {
            argv.push(a);
            continue;
        }
        match &*s {
            "--fast" => o.fast = true,
            "--v1" => o.v1 = true,
            "--v2" => o.v2 = true,
            "--exhaustive" => o.exhaustive = true,
            "--overwrite" => fl.overwrite = true,
            "--skip-existing" => fl.skip_existing = true,
            "--xz" => xz = true,
            "--jobs" => {
                let n = args.next().map(|(_, v)| v.to_string_lossy().into_owned()).unwrap_or_default();
                jobs = match n.parse::<usize>() {
                    Ok(j) if j > 0 => j,
                    _ => die("--jobs needs a number of 1 or more"),
                };
            }
            _ => die(&format!("unknown option {}", s)),
        }
    }
    if (o.v1 as u8 + o.v2 as u8 + o.exhaustive as u8) > 1 {
        die("--v1, --v2 and --exhaustive exclude each other");
    }
    if fl.overwrite && fl.skip_existing {
        die("--overwrite and --skip-existing exclude each other");
    }
    let argc = argv.len();
    let cmd = if argc > 1 { argv[1].to_string_lossy().into_owned() } else { String::new() };
    let dir_cmd = cmd == "pack-dir" || cmd == "unpack-dir";
    if (jobs != 0 && !dir_cmd && cmd != "verify") || ((fl.overwrite || fl.skip_existing) && !dir_cmd) {
        die("--jobs works with pack-dir, unpack-dir and verify; --overwrite and --skip-existing with pack-dir and unpack-dir");
    }
    if xz && cmd != "test" {
        die("--xz works with test");
    }
    let jobs = if jobs == 0 { default_jobs() } else { jobs };
    if argc == 4 && dir_cmd {
        return run_dir(cmd == "unpack-dir", Path::new(&argv[2]), Path::new(&argv[3]), jobs, &o, &fl);
    }
    if argc >= 3 && cmd == "verify" {
        return run_verify(&argv[2..], jobs);
    }
    if argc == 4 && argv[1] == "pack" {
        let d = read_file(&argv[2]);
        let n = d.len();
        let mut out = Vec::new();
        let mut st = Stats::default();
        let mode = pack(&mut out, &d, &mut st, &o).unwrap_or_else(|e| die(&e));
        write_file(&argv[3], &out);
        println!(
            "{} -> {} bytes ({:.1}%) {}, {} parsed, {} raw",
            n,
            out.len(),
            pct(out.len(), n),
            mode,
            st.parsed,
            st.raw
        );
        return 0;
    }
    if argc == 4 && argv[1] == "unpack" {
        let d = read_file(&argv[2]);
        match unpack_to(&d, Path::new(&argv[3]), true) {
            Ok(m) => println!("{} -> {} bytes, hash ok", d.len(), m),
            Err(e) => die(&format!("{}: {}", argv[2].to_string_lossy(), e)),
        }
        return 0;
    }
    if argc >= 3 && argv[1] == "test" {
        let mut bad = 0;
        let mut tot = [0f64; 3];
        let stdout = std::io::stdout();
        for a in &argv[2..] {
            let d = read_file(a);
            let n = d.len();
            let mut out = Vec::new();
            let mut st = Stats::default();
            let t0 = Instant::now();
            let mode = pack(&mut out, &d, &mut st, &o).unwrap_or("FAILED");
            let t1 = Instant::now();
            let ok = self_check(&out, &d).is_ok();
            let t2 = Instant::now();
            let xzn = if xz { xz_size(&d) } else { 0 };
            if !ok {
                bad += 1;
            }
            tot[0] += n as f64;
            tot[1] += xzn as f64;
            tot[2] += out.len() as f64;
            let s = a.to_string_lossy();
            let base = match s.rfind(['/', '\\']) {
                Some(p) => &s[p + 1..],
                None => &s[..],
            };
            let base: String = base.chars().take(50).collect();
            let mut line = format!("{} {:10} ", if ok { "OK " } else { "BAD" }, n);
            if xz {
                line += &format!("xz {:9} ", xzn);
            }
            line += &format!("dmz {:9} ({:5.1}%", out.len(), pct(out.len(), n));
            if xz && xzn != 0 {
                line += &format!(", {:5.1}% of xz", 100.0 * out.len() as f64 / xzn as f64);
            }
            line += &format!(
                ") pack {:6.2}s unpack {:6.2}s {} {} parsed {} raw  {}",
                (t1 - t0).as_secs_f64(),
                (t2 - t1).as_secs_f64(),
                mode,
                st.parsed,
                st.raw,
                base
            );
            let mut lock = stdout.lock();
            let _ = writeln!(lock, "{}", line);
            let _ = lock.flush();
        }
        let mut line = format!("TOTAL {:.0}", tot[0]);
        if xz {
            line += &format!(" xz {:.0}", tot[1]);
        }
        line += &format!(" dmz {:.0} ({:.1}%", tot[2], 100.0 * tot[2] / if tot[0] != 0.0 { tot[0] } else { 1.0 });
        if xz && tot[1] != 0.0 {
            line += &format!(", {:.1}% of xz", 100.0 * tot[2] / tot[1]);
        }
        line += &format!("), {} bad", bad);
        println!("{}", line);
        return if bad != 0 { 1 } else { 0 };
    }
    eprintln!(
        "usage:\n  dmpack pack [--v1|--v2|--exhaustive] [--fast] in.dm_26 out.dmz\n  dmpack unpack in.dmz out.dm_26\n  dmpack test [--v1|--v2|--exhaustive] [--fast] [--xz] demo.dm_26 ...\n  dmpack pack-dir [--v1|--v2|--exhaustive] [--fast] [--overwrite|--skip-existing] [--jobs N] IN_DIR OUT_DIR\n  dmpack unpack-dir [--overwrite|--skip-existing] [--jobs N] IN_DIR OUT_DIR\n  dmpack verify [--jobs N] file.dmz|folder ...\n\npack-dir / unpack-dir never replace an existing output unless --overwrite is given;\n--skip-existing leaves it and carries on (to resume an interrupted run)."
    );
    2
}

fn main() {
    /* a panic is reported as a refusal, never as a crash */
    std::panic::set_hook(Box::new(|info| {
        if std::env::var_os("DMPACK_PANIC_TRACE").is_some() {
            eprintln!("panic: {}", info);
        }
    }));
    let code = match catch_unwind(run) {
        Ok(c) => c,
        Err(_) => {
            eprintln!("internal error");
            2
        }
    };
    std::process::exit(code);
}
