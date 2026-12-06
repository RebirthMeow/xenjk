//! Format v2 (container mode 2): arithmetic-coded values under mixed context models, physics
//! and copy predictors, encrypted spec info. Port of dmz2.h; see the comments there.
//!
//! Every float expression keeps C's order and types: f64 where C computes in double, f32
//! where C computes in float. No mul_add anywhere (C is built with -ffp-contract=off).

use crate::common::*;
use crate::dm26_tables::*;

/* ------------------------------------------------------------------ deterministic trig */

fn d_sin_poly(x: f64) -> f64 {
    /* |x| <= pi/2 */
    let x2 = x * x;
    let mut t = x;
    let mut s = x;
    for k in 1..=9 {
        let k = k as f64;
        t = -t * x2 / ((2.0 * k) * (2.0 * k + 1.0));
        s += t;
    }
    s
}
fn d_sin(x: f64) -> f64 {
    const PI: f64 = 3.14159265358979323846;
    const TWO_PI: f64 = 6.28318530717958647692;
    if x != x || x > 1e9 || x < -1e9 {
        return 0.0;
    }
    let mut r = x - (x / TWO_PI + 0.5).floor() * TWO_PI; /* about [-pi, pi] */
    if r > PI / 2.0 {
        r = PI - r;
    } else if r < -PI / 2.0 {
        r = -PI - r;
    }
    d_sin_poly(r)
}
fn d_cos(x: f64) -> f64 {
    d_sin(x + 1.57079632679489661923)
}
const DEG: f64 = 3.14159265358979323846 / 180.0;

/* ------------------------------------------------------------------ binary arithmetic coder */

struct Ac {
    out: Vec<u8>,
    inp: Vec<u8>,
    inpos: usize,
    over: usize, /* decoder: bytes read past the end of the AC stream */
    x1: u32,
    x2: u32,
    x: u32,
    dec: bool,
}

impl Ac {
    #[inline]
    fn next(&mut self) -> u8 {
        if self.inpos < self.inp.len() {
            self.inpos += 1;
            self.inp[self.inpos - 1]
        } else {
            /* C feeds zeros forever; acval() fails once this passes 8 (damaged-file limit) */
            self.over += 1;
            0
        }
    }
    fn start_enc() -> Ac {
        Ac { out: Vec::new(), inp: Vec::new(), inpos: 0, over: 0, x1: 0, x2: 0xffff_ffff, x: 0, dec: false }
    }
    fn start_dec(p: &[u8]) -> Ac {
        let mut a = Ac { out: Vec::new(), inp: p.to_vec(), inpos: 0, over: 0, x1: 0, x2: 0xffff_ffff, x: 0, dec: true };
        for _ in 0..4 {
            a.x = (a.x << 8) | a.next() as u32;
        }
        a
    }
    fn flush(&mut self) {
        for _ in 0..4 {
            self.out.push((self.x1 >> 24) as u8);
            self.x1 <<= 8;
        }
    }
    /// p16 = P(bit == 1). Encoder: codes bit. Decoder: returns the decoded bit.
    #[inline]
    fn bit(&mut self, mut bit: i32, p16: u32) -> i32 {
        let xmid = self
            .x1
            .wrapping_add((((self.x2.wrapping_sub(self.x1)) as u64 * p16 as u64) >> 16) as u32);
        if self.dec {
            bit = (self.x <= xmid) as i32;
        }
        if bit != 0 {
            self.x2 = xmid;
        } else {
            self.x1 = xmid.wrapping_add(1);
        }
        while ((self.x1 ^ self.x2) & 0xff00_0000) == 0 {
            if !self.dec {
                self.out.push((self.x2 >> 24) as u8);
            }
            self.x1 <<= 8;
            self.x2 = (self.x2 << 8) | 255;
            if self.dec {
                self.x = (self.x << 8) | self.next() as u32;
            }
        }
        bit
    }
}

/* ------------------------------------------------------------------ context models and mixer */

const TBITS: u32 = 24;
const AUXN: usize = 1027;
const NIN: usize = 4;
const RLIMIT: u32 = 255;
const MIXLR: i32 = 1;

fn squash(d: i32) -> i32 {
    const T: [i32; 33] = [
        1, 2, 3, 6, 10, 16, 27, 45, 73, 120, 194, 310, 488, 747, 1101, 1546, 2047, 2549, 2994, 3348, 3607, 3785, 3901,
        3975, 4024, 4050, 4068, 4079, 4085, 4089, 4092, 4093, 4094,
    ];
    if d > 2047 {
        return 4095;
    }
    if d < -2047 {
        return 1;
    }
    let w = d & 127;
    let d = ((d >> 7) + 16) as usize;
    (T[d] * (128 - w) + T[d + 1] * w + 64) >> 7
}

struct Tabs {
    rtab: [u32; 256],
    stretch: [i16; 4096],
}
fn tabs() -> &'static Tabs {
    static T: std::sync::OnceLock<Tabs> = std::sync::OnceLock::new();
    T.get_or_init(|| {
        let mut rtab = [0u32; 256];
        for i in 0..256 {
            rtab[i] = (65536 * 2 / (2 * i as i32 + 3)) as u32;
        }
        let mut stretch = [0i16; 4096];
        let mut pi = 0i32;
        for x in -2047..=2047 {
            let v = squash(x);
            let mut j = pi;
            while j <= v {
                stretch[j as usize] = x as i16;
                j += 1;
            }
            pi = v + 1;
        }
        for j in pi..4096 {
            stretch[j as usize] = 2047;
        }
        Tabs { rtab, stretch }
    })
}

#[inline]
fn hash4(a: u32, b: u32, c: u32, d: u32) -> u32 {
    let mut h = a.wrapping_mul(0x9E37_79B1) ^ b.wrapping_add(0x7F4A_7C15).wrapping_mul(0x85EB_CA77);
    h ^= c.wrapping_add(0x1656_67B1).wrapping_mul(0xC2B2_AE3D);
    h ^= d.wrapping_add(0x27D4_EB2F).wrapping_mul(0x27D4_EB2F);
    h ^= h >> 15;
    h = h.wrapping_mul(0x2C1B_3C6D);
    h ^= h >> 13;
    h & ((1u32 << TBITS) - 1)
}

#[inline]
fn auxi(aux: i32) -> usize {
    if aux < 0 || aux >= 1026 {
        1026
    } else {
        aux as usize
    }
}

#[inline]
fn bitlen32(x: u32) -> i32 {
    (32 - x.leading_zeros()) as i32
}
#[inline]
fn orddist(a: u32, b: u32) -> u32 {
    let x = ford(a);
    let y = ford(b);
    if x > y {
        x - y
    } else {
        y - x
    }
}

/// C: model_reset() state
struct Model {
    mt: Box<[u32]>,
    mw: Vec<i32>,
    lk: Vec<u8>,
    lv: Vec<u32>,
    le: Vec<u8>,
    hist: Vec<u8>,
    gk: Vec<u8>,
}

impl Model {
    fn new() -> Model {
        let mut mw = vec![0i32; MAX_CTX * 4 * NIN];
        for (i, w) in mw.iter_mut().enumerate() {
            *w = if i % NIN == NIN - 1 { 0 } else { 22000 };
        }
        Model {
            mt: vec![32768u32; 1usize << TBITS].into_boxed_slice(),
            mw,
            lk: vec![255u8; MAX_CTX * AUXN],
            lv: vec![0u32; MAX_CTX * AUXN],
            le: vec![0u8; MAX_CTX * AUXN],
            hist: vec![0u8; MAX_CTX],
            gk: vec![0u8; MAX_CTX],
        }
    }
}

/* ------------------------------------------------------------------ model state */

const I_T: usize = 0;
const I_PY: usize = 1;
const I_PX: usize = 2;
const I_YAW: usize = 3;
const I_PZ: usize = 4;
const I_VX: usize = 6;
const I_VY: usize = 7;
const I_ETYPE: usize = 8;
const I_VZ: usize = 10;
const I_GND: usize = 22;
const I_SPEED: usize = 31;
const I_MD: usize = 51;
const I_O2Z: usize = 53;
const I_O2X: usize = 56;
const I_O2Y: usize = 60;
const PS_VIEWHEIGHT_NAME: usize = 22;
/* playerstate name ids for the model-4 physics (item 4) */
const PS_PY: usize = 1;
const PS_PX: usize = 2;
const PS_YAW: usize = 3;
const PS_PZ: usize = 5;
const PS_VX: usize = 6;
const PS_VY: usize = 7;
const PS_VZ: usize = 8;
const PS_SPEED: usize = 12;
const PS_GROUND: usize = 16;
const PS_MOVEDIR: usize = 30;
const PS_GRAVITY: usize = 46;
/* a physics body's six fields, in this order */
const VX: usize = 0;
const VY: usize = 1;
const VZ: usize = 2;
const PX: usize = 3;
const PY: usize = 4;
const PZ: usize = 5;
const BODY_E: [usize; 6] = [I_VX, I_VY, I_VZ, I_PX, I_PY, I_PZ];
const BODY_P: [usize; 6] = [PS_VX, PS_VY, PS_VZ, PS_PX, PS_PY, PS_PZ];

/// what the physics coder needs about one body (a player entity or the playerstate)
struct Body {
    ph: usize,      /* Phent index: entity number, or 1024 + playerstate slot */
    fl: [Fl; 6],    /* live values (VX..PZ) */
    of: [u32; 6],   /* values before this message */
    oyaw: u32,      /* yaw before this message */
    nyaw: Fl,       /* live yaw */
    ot: Slot,       /* time before this message */
    g0: bool,       /* on the ground before this message */
    ps: Option<usize>, /* playerstate: sl * PSN (speed, gravity, movementDir read from it) */
}
const NSTEP: usize = 3;
const STEPS: [f64; NSTEP] = [3.5, 4.0, 8.2];
const NHYP: usize = 5; /* keys-ground, keys-air, nokeys-ground, coast, base (v + a dt) */

const EC: usize = ENT_COUNT;
const PSN: usize = PS_NAME_COUNT;

#[derive(Clone, Copy, Default)]
struct Phent {
    ema: [f64; NSTEP],
    besth: [i32; 3],
    clamp: [i32; 3],
    pvx: f64,
    pvy: f64,
    pvz: f64,
    pvt: i64,
    pv_has: i32,
}

/// C: m2_t (flat arrays: [num * ENT_COUNT + i], [sl * PS_NAME_COUNT + name])
struct M2 {
    ef: Vec<u32>,
    ev: Vec<Slot>,
    et: Vec<Slot>,
    efp: Vec<u32>,
    etp: Vec<Slot>,
    ec: Vec<u8>,
    ev0t: Vec<Slot>,
    pc: Vec<u8>,
    pf: Vec<u32>,
    pfp: Vec<u32>,
    pft: Vec<Slot>,
    pftp: Vec<Slot>,
    pv: Vec<Slot>,
    parr: Vec<Slot>,
    s_time: Slot,
    m_ack: Slot,
    c_seq: Slot,
    area: [Slot; 256],
    phe: Vec<Phent>,
    ph_g: f64,
    psmatch: Vec<u8>,
    o2k: Vec<i16>,
    o2off: Vec<f32>,
    follow: i32,
    snap_end: bool,
    /* model 4: playerstate floats and ints at the start of the playerstate delta */
    ps_of: Vec<u32>,
    ps_ov: Vec<Slot>,
}

impl M2 {
    fn new() -> M2 {
        let n = MAX_GENTITIES * EC;
        M2 {
            ef: vec![0; n],
            ev: vec![Slot::default(); n],
            et: vec![Slot::default(); n],
            efp: vec![0; n],
            etp: vec![Slot::default(); n],
            ec: vec![0; n],
            ev0t: vec![Slot::default(); MAX_GENTITIES],
            pc: vec![0; 2 * PSN],
            pf: vec![0; 2 * PSN],
            pfp: vec![0; 2 * PSN],
            pft: vec![Slot::default(); 2 * PSN],
            pftp: vec![Slot::default(); 2 * PSN],
            pv: vec![Slot::default(); 2 * PSN],
            parr: vec![Slot::default(); 2 * 64],
            s_time: Slot::default(),
            m_ack: Slot::default(),
            c_seq: Slot::default(),
            area: [Slot::default(); 256],
            phe: vec![Phent::default(); MAX_GENTITIES + 2],
            ph_g: 800.0,
            psmatch: vec![0; MAX_GENTITIES],
            o2k: vec![0; MAX_GENTITIES],
            o2off: vec![0.0; MAX_GENTITIES],
            follow: -1,
            snap_end: false,
            ps_of: vec![0; 2 * PSN],
            ps_ov: vec![Slot::default(); 2 * PSN],
        }
    }
    #[inline]
    fn efv(&self, num: usize, i: usize) -> u32 {
        self.ef[num * EC + i]
    }
    #[inline]
    fn evv(&self, num: usize, i: usize) -> Slot {
        self.ev[num * EC + i]
    }
}

/// C: fl_t, a float with its time and the value/time before that
#[derive(Clone, Copy)]
enum Fl {
    E(usize), /* num * ENT_COUNT + i */
    P(usize), /* sl * PS_NAME_COUNT + name */
}

impl M2 {
    #[inline]
    fn fv(&self, f: Fl) -> u32 {
        match f {
            Fl::E(k) => self.ef[k],
            Fl::P(k) => self.pf[k],
        }
    }
    #[inline]
    fn ft(&self, f: Fl) -> Slot {
        match f {
            Fl::E(k) => self.et[k],
            Fl::P(k) => self.pft[k],
        }
    }
    #[inline]
    fn fpv(&self, f: Fl) -> u32 {
        match f {
            Fl::E(k) => self.efp[k],
            Fl::P(k) => self.pfp[k],
        }
    }
    #[inline]
    fn fpt(&self, f: Fl) -> Slot {
        match f {
            Fl::E(k) => self.etp[k],
            Fl::P(k) => self.pftp[k],
        }
    }
    /// C: fl_store()
    fn fl_store(&mut self, f: Fl, v: u32, now_has: bool, now: u32) {
        match f {
            Fl::E(k) => {
                if now_has {
                    self.efp[k] = self.ef[k];
                    self.etp[k] = self.et[k];
                    self.et[k] = Slot::set(now);
                }
                self.ef[k] = v;
            }
            Fl::P(k) => {
                if now_has {
                    self.pfp[k] = self.pf[k];
                    self.pftp[k] = self.pft[k];
                    self.pft[k] = Slot::set(now);
                }
                self.pf[k] = v;
            }
        }
    }

    fn accel2(&self, f: Fl) -> f64 {
        let t = self.ft(f);
        let pt = self.fpt(f);
        if t.has == 0 || pt.has == 0 {
            return 0.0;
        }
        let d = t.v as i64 - pt.v as i64;
        if d <= 0 || d > 1000 {
            return 0.0;
        }
        let a = (f32b(self.fv(f)) as f64 - f32b(self.fpv(f)) as f64) / (d as f64 / 1000.0);
        if a == a && a.abs() < 1e7 {
            a
        } else {
            0.0
        }
    }

    /// position: base + (v + a dt / 2) dt; velocity: v + a dt; anything else: last value
    fn float_pred2(&self, s: Fl, vel: Option<Fl>, is_vel: bool, now_has: bool, now: u32) -> u32 {
        let base = self.fv(s);
        let st = self.ft(s);
        if !now_has || st.has == 0 {
            return base;
        }
        let d = now as i64 - st.v as i64;
        if d <= 0 || d > 1000 {
            return base;
        }
        let dt = d as f64 / 1000.0;
        let b = f32b(base) as f64;
        if b != b {
            return base;
        }
        if is_vel {
            let a = self.accel2(s);
            if a == 0.0 {
                return base;
            }
            return to_f32(b + a * dt, base);
        }
        let vel = match vel {
            Some(v) => v,
            None => return base,
        };
        let v = f32b(self.fv(vel)) as f64;
        if v != v {
            return base;
        }
        let a = self.accel2(vel);
        if v == 0.0 && a == 0.0 {
            return base;
        }
        to_f32(b + (v + 0.5 * a * dt) * dt, base)
    }

    /// how far a velocity prediction is from the matching position's movement this update
    fn vel_hint2(&self, pos: Option<Fl>, pred: u32, now_has: bool, now: u32) -> i32 {
        let pos = match pos {
            Some(p) => p,
            None => return 0,
        };
        let t = self.ft(pos);
        let pt = self.fpt(pos);
        if !now_has || t.has == 0 || pt.has == 0 || t.v != now {
            return 0;
        }
        let d = t.v as i64 - pt.v as i64;
        if d <= 0 || d > 1000 {
            return 0;
        }
        let disp = (f32b(self.fv(pos)) as f64 - f32b(self.fpv(pos)) as f64) / (d as f64 / 1000.0);
        let db = to_f32(disp, pred);
        let a = ford(db);
        let b = ford(pred);
        1 + bitlen32(if a > b { a - b } else { b - a }) / 2
    }
}

fn to_f32(x: f64, fallback: u32) -> u32 {
    if x != x {
        return fallback;
    }
    let y = x as f32;
    if y.is_infinite() && !x.is_infinite() {
        return fallback;
    }
    fbits(y)
}

fn grid_idx(v: u32, idx: &mut i32) -> bool {
    let x = f32b(v);
    if !x.is_finite() {
        return false;
    }
    let r = (x as f64 * 65536.0 / 360.0).round_ties_even(); /* nearbyint, default rounding */
    if r < -32768.0 || r > 32767.0 {
        return false;
    }
    /* damaged-file check: rebuild the value from the integer index, as the decoder
    does. C compares r * c, which lets -0.0 through as index 0; the decoder then writes +0.0
    and the v2 round trip fails. This only changes the encoder, and only for -0.0. */
    let i = r as i32;
    if fbits((i as f64 * (360.0 / 65536.0)) as f32) != v {
        return false;
    }
    *idx = i;
    true
}
#[inline]
fn wrap16(x: i32) -> i32 {
    (x & 0xFFFF) as u16 as i16 as i32
}

/* ------------------------------------------------------------------ records */

const K_RAW: u8 = 0;
const K_SLOT: u8 = 1;
const K_PREV: u8 = 2;
const K_TEXT: u8 = 3;
const K_ECF: u8 = 4;
const K_PCF: u8 = 5;
const K_FZERO: u8 = 6;
const K_TRUNC: u8 = 7;
const K_FLOAT: u8 = 8;
const K_TRTIME: u8 = 9;
const K_EINT: u8 = 10;
const K_PINT: u8 = 11;
const K_PARR: u8 = 12;
const K_AREA: u8 = 13;
const K_ENTBEGIN: u8 = 14;
const K_SNAPEND: u8 = 15;
const K_STRBEGIN: u8 = 16;
/* model 4 helper records (never produced for model 3) */
const K_PSBEGIN: u8 = 17; /* start of the playerstate delta: snapshot the old values */
const K_IZERO: u8 = 18; /* entity eType sent as zero: the model's eType becomes 0 */
const SLOT_STIME: u32 = 0;
const SLOT_ACK: u32 = 1;

#[derive(Clone, Copy, Default)]
struct Rec {
    v: u32,     /* raw value read from / written to the message */
    aux: u32,   /* K_PREV prediction, K_SLOT which slot */
    ctx: u16,
    n: u8,
    kind: u8,
    ent: i16,   /* entity number, 1024 + playerstate slot, or -1 (also the model's aux) */
    field: i16, /* entity field index or playerstate name id */
    idx: i16,   /* index in its net field table (playerstate) */
    tag: u8,    /* playerstate table: 0 normal, 1 pilot, 2 vehicle */
    done: u8,
}

/// deferred-float groups for phase 2
struct Grp {
    ent: i32,
    of: [u32; EC],
    ov: [Slot; EC],
    r: Vec<u32>,
}

/// parse state (kept apart from the model so a failed parse can be rolled back)
#[derive(Clone, Copy, Default)]
struct P2 {
    snaps: [Snap; 32],
    snap_msg: i64,
    seq: i64,
}

const MAXKEYS: usize = 64;
/// Entity groups per message: the decoder refuses more (damaged-file limit), and the
/// encoder stores a message raw before it could need more: at most MAX_GROUPS - 2 entity
/// headers, plus the two lazily created playerstate groups.
const MAX_GROUPS: usize = 16384;
const SPEC_MAXBIN: usize = 1024;

/// What a v2 model version codes differently. Model 3 is all false (the C oracle); model 4
/// is the subset of model-4 items that paid for themselves (listed in docs/guide/dmpack.md).
#[derive(Clone, Copy, Default, PartialEq, Debug)]
pub struct Cfg {
    /// item 2: origin / origin2 copy pos.trBase in process_other
    pub o2copy: bool,
    /// item 3: playerstate view angles use the sign-magnitude angle-step coder
    pub ps_angles: bool,
    /// item 4: physics for the recorder's own movement when not following anyone
    pub ps_phys: bool,
    /// item 5: integer (K_TRUNC) player velocities go through the physics prediction
    pub trunc_phys: bool,
    /// item 6: a zero eType updates the model's eType
    pub etype_zero: bool,
    /// model 5: a prediction whose f32 arithmetic gives NaN uses CANON_NAN instead (the
    /// NaN's bits otherwise depend on the CPU: x86 and ARM differ for inf - inf)
    pub canon_nan: bool,
    /// model 5: a parsed message is at most MAX_MSGLEN bytes (the engine's own limit) and
    /// MSG_RECS records; longer messages are stored raw. Bounds the decoder's work and
    /// memory per message whatever a damaged file declares.
    pub msg_cap: bool,
}

/// the engine's largest message (qcommon.h MAX_MSGLEN)
const MAX_MSGLEN: usize = 49152;
/// records in one parsed model-5 message: every value record carries bits, and the zero-width
/// helper records (entity, playerstate and string starts, zero eTypes) each follow a read
const MSG_RECS: usize = 2 * MAX_MSGLEN * 8 + 1024;

/// the fixed prediction bits for a NaN arithmetic result (model 5)
const CANON_NAN: u32 = 0x7fc0_0000;

/// model 4 item mask: bit 0 item 2, bit 1 item 3, bit 2 item 4, bit 3 item 5, bit 4 item 6
const M4_MASK: u32 = 0b11111;

impl Cfg {
    pub fn from_mask(m: u32) -> Cfg {
        Cfg {
            o2copy: m & 1 != 0,
            ps_angles: m & 2 != 0,
            ps_phys: m & 4 != 0,
            trunc_phys: m & 8 != 0,
            etype_zero: m & 16 != 0,
            canon_nan: false,
            msg_cap: false,
        }
    }
    /// the coding switches for a model version read from (or written to) a file
    pub fn for_model(version: u32) -> Cfg {
        if version >= MODEL4_VERSION {
            let m5 = version >= MODEL5_VERSION;
            Cfg { canon_nan: m5, msg_cap: m5, ..Cfg::from_mask(m4_mask()) }
        } else {
            Cfg::default()
        }
    }
    /// f32 bits of x for use as a prediction (model 5: NaN gives CANON_NAN)
    #[inline]
    fn pred_bits(&self, x: f32) -> u32 {
        if self.canon_nan && x.is_nan() {
            CANON_NAN
        } else {
            fbits(x)
        }
    }
}

/// The fingerprint written for (and accepted as) a v2 model version. An experiments build
/// with a non-default DMPACK_M4_MASK gets a fingerprint of its own, so its files can never
/// pass for the real model (stock builds refuse them).
fn v2_fp(model: u32) -> [u8; 8] {
    if model >= MODEL4_VERSION && m4_mask() != M4_MASK {
        return model_fp_named(&format!("{}-mask-{}", model, m4_mask()));
    }
    match model {
        MODEL2_VERSION => cx().model2_fp,
        MODEL4_VERSION => cx().model4_fp,
        _ => cx().model5_fp,
    }
}

/// Experiment builds only (`--features experiments`): DMPACK_M4_MASK overrides the model-4
/// item set, for measuring each item alone. A production binary ignores it; files written
/// with a non-default mask get a fingerprint of their own (v2_fp).
fn m4_mask() -> u32 {
    #[cfg(feature = "experiments")]
    {
        use std::sync::OnceLock;
        static M: OnceLock<u32> = OnceLock::new();
        return *M.get_or_init(|| {
            std::env::var("DMPACK_M4_MASK").ok().and_then(|s| s.trim().parse::<u32>().ok()).unwrap_or(M4_MASK)
        });
    }
    #[allow(unreachable_code)]
    M4_MASK
}

/// The v2 model version new files are written with: 5, or 3 / 4 when DMPACK_WRITE_MODEL says
/// so (3 for parity tests against the C program, which is frozen at model 3). This switch is
/// live in every build on purpose: it only picks among released models, each of which has
/// its own fingerprint and is always readable. Any other value is refused.
pub fn write_model() -> u32 {
    match std::env::var("DMPACK_WRITE_MODEL") {
        Err(_) => MODEL5_VERSION,
        Ok(s) => match s.trim() {
            "3" => MODEL2_VERSION,
            "4" => MODEL4_VERSION,
            "5" | "" => MODEL5_VERSION,
            _ => die("DMPACK_WRITE_MODEL must be 3, 4 or 5"),
        },
    }
}

struct V2<'a> {
    cx: &'static Cx,
    cfg: Cfg,
    tabs: &'static Tabs,
    model: Model,
    ac: Ac,
    m: M2,
    p2: P2,
    recs: Vec<Rec>,
    groups: Vec<Grp>,
    ngrp: usize,
    grp_of: [i32; 1026],
    ent2: i32,
    nentbegin: usize,
    msgbits: usize, /* decoder, model 5: bits in this message's records so far */
    packing: bool,
    rd: BReader<'a>,
    src: ByteSrc, /* decoder: text/raw byte stream, read on demand */
    _p: std::marker::PhantomData<&'a ()>,
    bout: Vec<u8>, /* encoder: text/raw byte stream */
    keys: Vec<[u8; 32]>,
    enck_at: Vec<i64>,
    enck_key: Vec<i32>,
    cmdidx: i64,
    sbuf: [u8; 1100],
    slen: usize,
    q: [u8; 1200],
    qlen: usize,
    qpos: usize,
}

impl<'a> V2<'a> {
    fn new(ac: Ac, cfg: Cfg) -> V2<'a> {
        V2 {
            cx: cx(),
            cfg,
            tabs: tabs(),
            model: Model::new(),
            ac,
            m: M2::new(),
            p2: P2::default(),
            recs: Vec::new(),
            groups: Vec::new(),
            ngrp: 0,
            grp_of: [-1; 1026],
            ent2: -1,
            nentbegin: 0,
            msgbits: 0,
            packing: false,
            rd: BReader { d: &[], n: 0, pos: 0 },
            src: ByteSrc::empty(),
            _p: std::marker::PhantomData,
            bout: Vec::new(),
            keys: Vec::new(),
            enck_at: Vec::new(),
            enck_key: Vec::new(),
            cmdidx: -1,
            sbuf: [0; 1100],
            slen: 0,
            q: [0; 1200],
            qlen: 0,
            qpos: 0,
        }
    }

    /* ---------------------------------------------------------------- mixer */

    /// one binary decision from ns hashed models, mixed; returns the (de)coded bit
    #[inline]
    fn cmix(&mut self, bit: i32, slots: &[u32; 3], ctx: usize, role: usize) -> i32 {
        const NS: usize = 3;
        let mut st = [0i32; NIN];
        let wbase = (ctx * 4 + role) * NIN;
        let w: &mut [i32] = &mut self.model.mw[wbase..wbase + NIN];
        let mt = &mut self.model.mt;
        let stretch = &self.tabs.stretch;
        let mut dot: i64 = 0;
        for i in 0..NS {
            st[i] = stretch[((mt[slots[i] as usize] & 0xFFFF) >> 4) as usize] as i32;
            dot += w[i] as i64 * st[i] as i64;
        }
        st[NS] = 256;
        dot += w[NS] as i64 * 256;
        let pr = squash((dot >> 16) as i32);
        let mut p16 = (pr as u32) << 4;
        if p16 < 32 {
            p16 = 32;
        }
        if p16 > 65503 {
            p16 = 65503;
        }
        let bit = self.ac.bit(bit, p16);
        let err = ((bit << 12) - pr) * MIXLR;
        for i in 0..=NS {
            w[i] = w[i].wrapping_add((st[i] * err) >> 10);
        }
        let rtab = &self.tabs.rtab;
        for i in 0..NS {
            let s = mt[slots[i] as usize];
            let mut p = s & 0xFFFF;
            let mut n = s >> 16;
            let target: i32 = if bit != 0 { 65535 } else { 0 };
            p = (p as i32 + (((target - p as i32) as i64 * rtab[n as usize] as i64) >> 16) as i32) as u32;
            if n < RLIMIT {
                n += 1;
            }
            mt[slots[i] as usize] = p | n << 16;
        }
        bit
    }

    /// Code an n-bit value (already a zigzag residual where predicted). aux: entity
    /// number, 1024 + playerstate slot, or -1. Returns the value (decoded when decoding).
    fn acval(&mut self, ctx: usize, n: u32, v: u32, aux: i32, hint: i32) -> Res<u32> {
        let r = self.acval_inner(ctx, n, v, aux, hint)?;
        /* damaged-file check: the coder reads at most 4 bytes ahead plus the 4-byte
        flush, so more than 8 bytes past the end means a truncated or damaged stream */
        if self.ac.over > 8 {
            bail!("AC stream exhausted");
        }
        Ok(r)
    }

    fn acval_inner(&mut self, ctx: usize, n: u32, mut v: u32, aux: i32, hint: i32) -> Res<u32> {
        let dec = self.ac.dec;
        let ai = ctx * AUXN + auxi(aux);
        let c = ctx as u32;
        if n == 1 {
            let lk = self.model.lk[ai] as u32;
            let h = self.model.hist[ctx] as u32;
            let sl = [hash4(c, 1, lk, h & 3), hash4(c, 2, h & 63, 0), hash4(c, 3, lk, 0)];
            v = self.cmix((v & 1) as i32, &sl, ctx, 0) as u32;
            self.model.lk[ai] = v as u8;
            self.model.hist[ctx] = (self.model.hist[ctx] << 1) | v as u8;
            return Ok(v);
        }
        if n == 16 && (self.cx.is_ea[ctx] || (self.cfg.ps_angles && self.cx.is_pa[ctx])) && aux >= 0 {
            /* entity angle steps: sign and magnitude, per-entity contexts */
            let mut m: u32 = 0;
            let mut sg: i32 = 0;
            let mut k: i32 = 0;
            if !dec {
                let x: i32 = if v & 1 != 0 { -(((v + 1) >> 1) as i32) } else { (v >> 1) as i32 };
                m = if x < 0 { x.wrapping_neg() as u32 } else { x as u32 };
                sg = (x < 0) as i32;
                k = bitlen32(m);
            }
            let a = aux as u32;
            let mut node: i32 = 1;
            for b in (0..=4).rev() {
                let lk = self.model.lk[ai] as u32;
                let le = self.model.le[ai] as u32;
                let sl = [
                    hash4(c, (5000 + node) as u32, lk, a),
                    hash4(c, (5100 + node) as u32, lk, le),
                    hash4(c, (5200 + node) as u32, a, 0),
                ];
                let bit = self.cmix((k >> b) & 1, &sl, ctx, 2);
                node = node * 2 + bit;
            }
            k = node - 32;
            if k > 16 {
                bail!("bad angle step");
            }
            if k != 0 {
                let le = self.model.le[ai] as u32;
                let sl = [hash4(c, 5300, a, le & 1), hash4(c, 5301, k as u32, le & 1), hash4(c, 5302, a, k as u32)];
                sg = self.cmix(sg, &sl, ctx, 0);
            } else {
                sg = 0;
            }
            let mut prefix: u32 = 1;
            let mut mm: u32 = if k != 0 { 1u32 << (k - 1) } else { 0 };
            let mut i = k - 2;
            while i >= 0 {
                let sl = [
                    hash4(c, (6000 + k) as u32, prefix, a),
                    hash4(c, (7000 + k) as u32, prefix, 0),
                    hash4(c, (8000 + k * 40 + i) as u32, a, sg as u32),
                ];
                let bit = self.cmix(((m >> i) & 1) as i32, &sl, ctx, 3);
                if bit != 0 {
                    mm |= 1u32 << i;
                }
                prefix = prefix.wrapping_mul(2).wrapping_add(bit as u32);
                i -= 1;
            }
            self.model.lk[ai] = k as u8;
            self.model.le[ai] = sg as u8;
            let x: i32 = if sg != 0 { -(mm as i32) } else { mm as i32 };
            return Ok(if x < 0 { ((-2 * x - 1) as u32) & 0xFFFF } else { ((2 * x) as u32) & 0xFFFF });
        }
        if self.model.lk[ai] != 255 {
            /* same value as last time in this slot? */
            let le = self.model.le[ai] as u32;
            let h = self.model.hist[ctx] as u32;
            let lk = self.model.lk[ai] as u32;
            let sl = [hash4(c, 100, le, 0), hash4(c, 101, h & 15, 0), hash4(c, 102, lk, 0)];
            let eq = self.cmix((!dec && v == self.model.lv[ai]) as i32, &sl, ctx, 1);
            self.model.le[ai] = (((self.model.le[ai] as i32) << 1 | eq) & 3) as u8;
            self.model.hist[ctx] = ((self.model.hist[ctx] as i32) << 1 | eq) as u8;
            if eq != 0 {
                return Ok(self.model.lv[ai]);
            }
        }
        let mut k: i32 = 0;
        if !dec {
            k = bitlen32(v);
        }
        let mut node: i32 = 1;
        let hu = hint as u32;
        for b in (0..=5).rev() {
            let lk = self.model.lk[ai] as u32;
            let gk = self.model.gk[ctx] as u32;
            let sl = [
                hash4(c, (2 + node) as u32, lk, n | hu << 8),
                hash4(c, (70 + node) as u32, gk, hu),
                hash4(c, (140 + node) as u32, 0, n),
            ];
            let bit = self.cmix((k >> b) & 1, &sl, ctx, 2);
            node = node * 2 + bit;
        }
        k = node - 64;
        if k > n as i32 {
            bail!("bad value length");
        }
        let mut prefix: u32 = 1;
        let mut val: u32 = if k != 0 { 1u32 << (k - 1) } else { 0 };
        let mut i = k - 2;
        while i >= 0 {
            let depth = k - 2 - i;
            let lk = self.model.lk[ai] as u32;
            let sl = [
                hash4(c, (200 + k * 40 + i) as u32, if depth < 3 { prefix } else { 0 }, if depth < 3 { lk } else { 255 }),
                hash4(c, (2000 + i) as u32, 0, 0),
                hash4(c, (3000 + k * 40 + i) as u32, if depth < 6 { prefix } else { 0 }, 0),
            ];
            let bit = self.cmix(((v >> i) & 1) as i32, &sl, ctx, 3);
            if bit != 0 {
                val |= 1u32 << i;
            }
            prefix = prefix.wrapping_mul(2).wrapping_add(bit as u32);
            i -= 1;
        }
        self.model.lv[ai] = val;
        self.model.lk[ai] = k as u8;
        self.model.gk[ctx] = k as u8;
        Ok(val)
    }

    /// predicted n-bit value: codes the zigzag residual; returns the value
    fn acpred(&mut self, ctx: usize, n: u32, v: u32, pred: u32, aux: i32, hint: i32) -> Res<u32> {
        let m = maskn(n);
        let z = if self.ac.dec { 0 } else { zig(v.wrapping_sub(pred) & m, n) };
        let z = self.acval(ctx, n, z, aux, hint)?;
        Ok(if self.ac.dec { unzig(z, n).wrapping_add(pred) & m } else { v })
    }
    /// 32-bit float bits, residual in float order
    fn acfloat(&mut self, ctx: usize, v: u32, pred: u32, aux: i32, hint: i32) -> Res<u32> {
        let z = if self.ac.dec { 0 } else { zig(ford(v).wrapping_sub(ford(pred)), 32) };
        let z = self.acval(ctx, 32, z, aux, hint)?;
        Ok(if self.ac.dec { funord(unzig(z, 32).wrapping_add(ford(pred))) } else { v })
    }

    /* ---------------------------------------------------------------- records */

    #[allow(clippy::too_many_arguments)]
    fn r2(&mut self, kind: u8, ctx: usize, n: u32, field: i32, idx: i32, tag: i32, aux: u32) -> Res<u32> {
        if self.recs.len() > (1usize << 22) || (self.cfg.msg_cap && self.recs.len() >= MSG_RECS) {
            bail!("message too large");
        }
        if self.cfg.msg_cap && !self.packing {
            self.msgbits += n as usize;
            if self.msgbits > MAX_MSGLEN * 8 {
                bail!("message too large");
            }
        }
        let mut r = Rec {
            kind,
            ctx: ctx as u16,
            n: n as u8,
            field: field as i16,
            idx: idx as i16,
            tag: tag as u8,
            aux,
            ent: self.ent2 as i16,
            done: 0,
            v: 0,
        };
        let i = self.recs.len();
        if kind == K_ENTBEGIN {
            self.nentbegin += 1;
            if self.packing && self.nentbegin > MAX_GROUPS - 2 {
                bail!("too many entity groups");
            }
        }
        if self.packing {
            r.v = if n != 0 { self.rd.read(n)? } else { 0 };
            self.recs.push(r);
            return Ok(r.v);
        }
        self.recs.push(r);
        self.m2_p1(i)?;
        Ok(self.recs[i].v)
    }

    /* ---------------------------------------------------------------- v2 parser */

    fn read_string2(&mut self, ctx: usize, limit: i32, big: bool) -> Res<()> {
        let mut n = 0i32;
        self.r2(K_STRBEGIN, ctx, 0, 0, 0, 0, 0)?;
        loop {
            if self.r2(K_TEXT, ctx, 8, 0, 0, 0, 0)? == 0 {
                break;
            }
            n += 1;
            if if big { n >= limit - 1 } else { n > limit - 1 } {
                break;
            }
        }
        Ok(())
    }

    fn read_delta_entity2(&mut self, num: i32) -> Res<()> {
        let cx = self.cx;
        let saved = self.ent2;
        self.ent2 = num;
        self.r2(K_ENTBEGIN, 0, 0, 0, 0, 0, 0)?;
        if self.r2(K_RAW, cx.e_rm, 1, 0, 0, 0, 0)? != 0 {
            self.ent2 = saved;
            return Ok(());
        }
        if self.r2(K_RAW, cx.e_nd, 1, 0, 0, 0, 0)? == 0 {
            self.ent2 = saved;
            return Ok(());
        }
        let lc = self.r2(K_RAW, cx.e_lc, 8, 0, 0, 0, 0)? as usize;
        if lc > ENT_COUNT {
            bail!("entity lc");
        }
        for i in 0..lc {
            let bits = ENT_BITS[i];
            let fi = i as i32;
            if self.r2(K_ECF, 0, 1, fi, 0, 0, 0)? == 0 {
                continue;
            }
            if bits == 0 {
                if self.r2(K_RAW, cx.e_z[i], 1, fi, 0, 0, 0)? == 0 {
                    self.r2(K_FZERO, 0, 0, fi, 0, 0, 0)?;
                    continue;
                }
                if self.r2(K_RAW, cx.e_f[i], 1, fi, 0, 0, 0)? == 0 {
                    self.r2(K_TRUNC, cx.e_t[i], FLOAT_INT_BITS, fi, 0, 3, 0)?;
                } else {
                    self.r2(K_FLOAT, cx.e_F[i], 32, fi, 0, 3, 0)?;
                }
            } else if self.r2(K_RAW, cx.e_z[i], 1, fi, 0, 0, 0)? != 0 {
                if i == 0 {
                    self.r2(K_TRTIME, cx.e_v[0], 32, 0, 0, 0, 0)?;
                } else {
                    self.r2(K_EINT, cx.e_v[i], bits.unsigned_abs(), fi, 0, 0, 0)?;
                }
            } else if i == I_ETYPE && self.cfg.etype_zero {
                self.r2(K_IZERO, 0, 0, fi, 0, 0, 0)?;
            }
        }
        self.ent2 = saved;
        Ok(())
    }

    fn read_delta_ps2(&mut self, vehicle: bool, from_veh: u32) -> Res<u32> {
        let cx = self.cx;
        let sl = if vehicle { 1 } else { 0 };
        let saved = self.ent2;
        self.ent2 = 1024 + sl;
        if self.cfg.ps_phys {
            self.r2(K_PSBEGIN, 0, 0, 0, 0, 0, 0)?;
        }
        let t: usize = if vehicle {
            2
        } else if self.r2(K_RAW, cx.p_pilot, 1, 0, 0, 0, 0)? != 0 {
            1
        } else {
            0
        };
        let (bits_a, name_a, count): (&[i32], &[i32], usize) = match t {
            0 => (&PLAYER_BITS, &PLAYER_NAME, PLAYER_COUNT),
            1 => (&PILOT_BITS, &PILOT_NAME, PILOT_COUNT),
            _ => (&VEHICLE_BITS, &VEHICLE_NAME, VEHICLE_COUNT),
        };
        let tg = &cx.tag[t];
        let ti = t as i32;
        let mut veh = from_veh;
        let lc = self.r2(K_RAW, tg.lc, 8, 0, 0, 0, 0)?;
        if lc as i32 > count as i32 {
            bail!("ps lc");
        }
        for i in 0..lc as usize {
            let name = name_a[i];
            let bits = bits_a[i];
            if self.r2(K_PCF, 0, 1, name, i as i32, ti, 0)? == 0 {
                continue;
            }
            if bits == 0 {
                if self.r2(K_RAW, tg.f[i], 1, name, i as i32, ti, 0)? == 0 {
                    self.r2(K_TRUNC, tg.t[i], FLOAT_INT_BITS, name, i as i32, ti, 0)?;
                } else {
                    self.r2(K_FLOAT, tg.F[i], 32, name, i as i32, ti, 0)?;
                }
            } else {
                let v = self.r2(K_PINT, tg.v[i], bits.unsigned_abs(), name, i as i32, ti, 0)?;
                if name as usize == PS_VEHICLENUM {
                    veh = v;
                }
            }
        }
        if self.r2(K_RAW, tg.arr, 1, 0, 0, 0, 0)? != 0 {
            const WIDTH: [u32; 4] = [16, 16, 16, 32];
            for g in 0..4 {
                if self.r2(K_RAW, tg.grp[g], 1, 0, 0, 0, 0)? == 0 {
                    continue;
                }
                let mask = self.r2(K_RAW, tg.grpm[g], 16, 0, 0, 0, 0)?;
                for i in 0..16 {
                    if mask >> i & 1 != 0 {
                        let w = if g == 0 && i == STAT_WEAPONS { MAX_WEAPONS } else { WIDTH[g] };
                        self.r2(K_PARR, tg.grpi[g][i], w, (g * 16 + i) as i32, 0, ti, 0)?;
                    }
                }
            }
        }
        self.ent2 = saved;
        Ok(veh)
    }

    fn parse_snapshot2(&mut self) -> Res<()> {
        let cx = self.cx;
        self.r2(K_SLOT, cx.s_time, 32, 0, 0, 0, SLOT_STIME)?;
        let dn = self.r2(K_RAW, cx.s_delta, 8, 0, 0, 0, 0)?;
        self.r2(K_RAW, cx.s_flags, 8, 0, 0, 0, 0)?;
        let msgnum = self.p2.seq;
        let mut delta: i64 = if dn == 0 { -1 } else { msgnum - dn as i64 };
        let mut valid = false;
        let mut old: Option<usize> = None;
        if delta <= 0 {
            valid = true;
        } else {
            let mut o = (delta & PACKET_MASK) as usize;
            if self.p2.snaps[o].valid == 0 {
                while (delta & PACKET_MASK) != (msgnum & PACKET_MASK) && self.p2.snaps[o].valid == 0 {
                    delta += 1;
                    o = (delta & PACKET_MASK) as usize;
                }
            }
            old = Some(o);
            if self.p2.snaps[o].valid != 0 && self.p2.snaps[o].message_num == delta {
                valid = true;
            }
        }
        let alen = self.r2(K_RAW, cx.s_alen, 8, 0, 0, 0, 0)?;
        /* the engine refuses an area mask over 32 bytes (cl_parse.cpp); store such a message raw */
        if self.packing && alen > 32 {
            bail!("area mask too long");
        }
        for i in 0..alen {
            self.r2(K_AREA, cx.s_area, 8, i as i32, 0, 0, 0)?;
        }
        let from = match old {
            Some(o) => self.p2.snaps[o].vehnum,
            None => 0,
        };
        let veh = self.read_delta_ps2(false, from)?;
        if veh != 0 {
            self.read_delta_ps2(true, 0)?;
        }
        let mut prev = 0u32;
        loop {
            self.ent2 = prev as i32; /* entity numbers: model context is the previous number */
            let num = self.r2(K_PREV, cx.s_num, GENTITYNUM_BITS, 0, 0, 0, prev)?;
            self.ent2 = -1;
            if num as usize == MAX_GENTITIES - 1 {
                break;
            }
            prev = num;
            self.read_delta_entity2(num as i32)?;
        }
        self.r2(K_SNAPEND, 0, 0, 0, 0, 0, 0)?;
        if valid {
            let mut o = self.p2.snap_msg + 1;
            if msgnum - o >= PACKET_MASK + 1 {
                o = msgnum - PACKET_MASK;
            }
            while o < msgnum {
                let k = (o & PACKET_MASK) as usize;
                if self.p2.snaps[k].valid != 0 {
                    self.p2.snaps[k].valid = 0;
                }
                o += 1;
            }
            self.p2.snaps[(msgnum & PACKET_MASK) as usize] = Snap { valid: 1, message_num: msgnum, vehnum: veh };
            self.p2.snap_msg = msgnum;
        }
        Ok(())
    }

    fn parse_gamestate2(&mut self) -> Res<()> {
        let cx = self.cx;
        self.p2.snaps = [Snap::default(); 32];
        self.p2.snap_msg = 0;
        self.r2(K_SLOT, cx.g_cseq, 32, 0, 0, 0, 2 /* SLOT_CSEQ */)?;
        let mut prev = 0xFFFF_FFFFu32;
        loop {
            let cmd = self.r2(K_RAW, cx.g_cmd, 8, 0, 0, 0, 0)?;
            if cmd == SVC_EOF {
                break;
            }
            if cmd == SVC_CONFIGSTRING {
                prev = self.r2(K_PREV, cx.g_csi, 16, 0, 0, 0, prev.wrapping_add(1) & 0xFFFF)?;
                /* the engine refuses an index from MAX_CONFIGSTRINGS on; store such a message raw */
                if self.packing && prev >= MAX_CONFIGSTRINGS {
                    bail!("configstring index out of range");
                }
                self.read_string2(cx.g_cs, 8192, true)?;
            } else if cmd == SVC_BASELINE {
                let num = self.r2(K_RAW, cx.g_bnum, GENTITYNUM_BITS, 0, 0, 0, 0)?;
                self.read_delta_entity2(num as i32)?;
            } else {
                bail!("bad gamestate command");
            }
        }
        self.r2(K_RAW, cx.g_client, 32, 0, 0, 0, 0)?;
        self.r2(K_RAW, cx.g_feed, 32, 0, 0, 0, 0)?;
        self.r2(K_RAW, cx.g_rmg, 16, 0, 0, 0, 0)?;
        Ok(())
    }

    fn parse_message2(&mut self) -> Res<()> {
        let cx = self.cx;
        self.ent2 = -1;
        self.r2(K_SLOT, cx.m_ack, 32, 0, 0, 0, SLOT_ACK)?;
        loop {
            let cmd = self.r2(K_RAW, cx.m_cmd, 8, 0, 0, 0, 0)?;
            if cmd == SVC_EOF {
                return Ok(());
            }
            match cmd {
                SVC_NOP | SVC_MAPCHANGE => {}
                SVC_SERVERCOMMAND => {
                    self.r2(K_SLOT, cx.c_seq, 32, 0, 0, 0, 2 /* SLOT_CSEQ */)?;
                    self.read_string2(cx.c_str, 1024, false)?;
                }
                SVC_SNAPSHOT => self.parse_snapshot2()?,
                SVC_GAMESTATE => self.parse_gamestate2()?,
                SVC_SETGAME => {
                    for _ in 0..64 {
                        if self.r2(K_TEXT, cx.m_game, 8, 0, 0, 0, 0)? == 0 {
                            break;
                        }
                    }
                }
                _ => bail!("unsupported command"),
            }
        }
    }

    /// C: try_parse2() with the journal: a failed parse leaves P2 as it was
    fn try_parse2(&mut self) -> bool {
        let saved = self.p2;
        if self.parse_message2().is_err() {
            self.p2 = saved;
            return false;
        }
        true
    }

    /* ---------------------------------------------------------------- encrypted spec info */

    fn key_for(&self, idx: i64) -> i32 {
        for i in 0..self.enck_at.len() {
            if self.enck_at[i] > idx {
                return self.enck_key[i];
            }
        }
        -1
    }

    /// pre-scan: one finished c.str string
    fn scan_string(&mut self, s: &[u8], idx: i64) {
        const PRE: &[u8] = b"kls -1 -1 enck ";
        let pl = PRE.len();
        let n = s.len();
        if n < pl + 67 || &s[..pl] != PRE {
            return;
        }
        let mut p = pl;
        while p < n && s[p].is_ascii_digit() {
            p += 1;
        }
        if p == pl || p + 67 != n || s[p] != b' ' || s[p + 1] != b'"' || s[n - 1] != b'"' {
            return;
        }
        let mut key = [0u8; 32];
        for i in 0..32 {
            let a = hexval(s[p + 2 + 2 * i]);
            let b = hexval(s[p + 3 + 2 * i]);
            if a < 0 || b < 0 {
                return;
            }
            key[i] = (a << 4 | b) as u8;
        }
        let k = match self.keys.iter().position(|x| *x == key) {
            Some(k) => k,
            None => {
                if self.keys.len() == MAXKEYS {
                    return;
                }
                self.keys.push(key);
                self.keys.len() - 1
            }
        };
        if self.enck_at.len() == MAXKEYS * 4 {
            return;
        }
        self.enck_at.push(idx);
        self.enck_key.push(k as i32);
    }

    /// at the opening quote of a spec-info payload (record i). Encoder: write a flag byte, and
    /// when the payload can be rebuilt exactly, its plaintext; the payload's own records are
    /// then not written. Decoder: the reverse, queueing the rebuilt payload chars.
    fn spec_payload(&mut self, i: usize, nonce: u64, ctr: u64) -> Res<()> {
        let mut bin = [0u8; SPEC_MAXBIN + 8];
        let mut chk = [0u8; 1100];
        if self.ac.dec {
            let flag = match self.src.byte()? {
                Some(f) => f as usize,
                None => bail!("byte stream exhausted"),
            };
            if flag == 0 {
                return Ok(());
            }
            let mut lb = [0u8; 2];
            if flag > self.keys.len() || !self.src.take(&mut lb)? {
                bail!("bad spec info entry");
            }
            let l = lb[0] as usize | (lb[1] as usize) << 8;
            if l == 0 || l > SPEC_MAXBIN || !self.src.take(&mut bin[..l])? {
                bail!("bad spec info entry");
            }
            chacha20_xor(&mut bin[..l], &self.keys[flag - 1], nonce, ctr);
            self.qlen = pack7(&bin[..l], &mut self.q);
            self.qpos = 0;
            return Ok(());
        }
        let k = self.key_for(self.cmdidx);
        let mut j = i + 1;
        let mut m = 0usize;
        let nrec = self.recs.len();
        while j < nrec && self.recs[j].kind == K_TEXT && self.recs[j].v >= 0x80 && m < chk.len() {
            chk[m] = self.recs[j].v as u8;
            m += 1;
            j += 1;
        }
        let mut ok = k >= 0
            && m > 0
            && j + 1 < nrec
            && self.recs[j].kind == K_TEXT
            && self.recs[j].v == b'"' as u32
            && self.recs[j + 1].kind == K_TEXT
            && self.recs[j + 1].v == 0;
        let mut l = 0usize;
        if ok {
            l = unpack7(&chk[..m], &mut bin);
            let mut re = [0u8; 1100];
            ok = l > 0 && l <= SPEC_MAXBIN && pack7(&bin[..l], &mut re) == m && re[..m] == chk[..m];
        }
        if !ok {
            self.bout.push(0);
            return Ok(());
        }
        let key = self.keys[k as usize];
        chacha20_xor(&mut bin[..l], &key, nonce, ctr);
        self.bout.push((k + 1) as u8);
        self.bout.push(l as u8);
        self.bout.push((l >> 8) as u8);
        self.bout.extend_from_slice(&bin[..l]);
        for t in i + 1..i + 1 + m {
            self.recs[t].done = 2;
        }
        Ok(())
    }

    /* ---------------------------------------------------------------- phase 1 */

    fn new_group(&mut self, ent: i32) -> Res<usize> {
        /* damaged-file check: a real message has at most ~1026 groups */
        if self.ngrp >= MAX_GROUPS {
            bail!("too many entity groups");
        }
        if self.ngrp == self.groups.len() {
            self.groups.push(Grp { ent: 0, of: [0; EC], ov: [Slot::default(); EC], r: Vec::new() });
        }
        let gi = self.ngrp;
        let g = &mut self.groups[gi];
        g.ent = ent;
        g.r.clear();
        if ent < 1024 {
            let b = ent as usize * EC;
            g.of.copy_from_slice(&self.m.ef[b..b + EC]);
            g.ov.copy_from_slice(&self.m.ev[b..b + EC]);
        }
        self.grp_of[ent as usize] = gi as i32;
        self.ngrp += 1;
        Ok(gi)
    }

    fn group_add(&mut self, ent: i32, ri: usize) -> Res<()> {
        let gi = self.grp_of[ent as usize];
        let gi = if gi >= 0 { gi as usize } else { self.new_group(ent)? };
        self.groups[gi].r.push(ri as u32);
        Ok(())
    }

    fn rec_now(&self, r: &Rec) -> (bool, u32) {
        if r.ent < 1024 {
            let s = self.m.evv(r.ent as usize, 0);
            (s.has != 0, s.v)
        } else {
            let s = self.m.pv[(r.ent as usize - 1024) * PSN + PS_COMMANDTIME];
            (s.has != 0, s.v)
        }
    }
    fn rec_fl(r: &Rec) -> Fl {
        if r.ent < 1024 {
            Fl::E(r.ent as usize * EC + r.field as usize)
        } else {
            Fl::P((r.ent as usize - 1024) * PSN + r.field as usize)
        }
    }

    fn m2_p1(&mut self, i: usize) -> Res<()> {
        let cx = self.cx;
        let r = self.recs[i];
        let dec = self.ac.dec;
        let ent = r.ent as i32;
        match r.kind {
            K_RAW => {
                self.recs[i].v = self.acval(r.ctx as usize, r.n as u32, r.v, ent, 0)?;
            }
            K_SLOT => {
                let pred = match r.aux {
                    SLOT_STIME => self.m.s_time.v,
                    SLOT_ACK => self.m.m_ack.v,
                    _ => self.m.c_seq.v,
                };
                let v = self.acpred(r.ctx as usize, 32, r.v, pred, -1, 0)?;
                self.recs[i].v = v;
                match r.aux {
                    SLOT_STIME => self.m.s_time = Slot::set(v),
                    SLOT_ACK => self.m.m_ack = Slot::set(v),
                    _ => self.m.c_seq = Slot::set(v),
                }
            }
            K_AREA => {
                let f = r.field as usize;
                let v = self.acpred(r.ctx as usize, 8, r.v, self.m.area[f].v, -1, 0)?;
                self.recs[i].v = v;
                self.m.area[f] = Slot::set(v);
            }
            K_PREV => {
                self.recs[i].v = self.acpred(r.ctx as usize, r.n as u32, r.v, r.aux, ent, 0)?;
            }
            K_STRBEGIN => {
                self.slen = 0;
                self.qlen = 0;
                self.qpos = 0;
                if r.ctx as usize == cx.c_str {
                    self.cmdidx += 1;
                }
            }
            K_TEXT => {
                let mut v = r.v;
                if dec {
                    if self.qpos < self.qlen {
                        v = self.q[self.qpos] as u32;
                        self.qpos += 1;
                    } else {
                        v = match self.src.byte()? {
                            Some(b) => b as u32,
                            None => bail!("byte stream exhausted"),
                        };
                    }
                    self.recs[i].v = v;
                } else if r.done != 2 {
                    self.bout.push(v as u8);
                }
                if r.ctx as usize == cx.c_str && self.slen < self.sbuf.len() {
                    self.sbuf[self.slen] = v as u8;
                    self.slen += 1;
                    if v == b'"' as u32 {
                        if let Some((nonce, ctr)) = spec_header(&self.sbuf[..self.slen]) {
                            self.spec_payload(i, nonce, ctr)?;
                        }
                    }
                }
            }
            K_ECF => {
                let k = r.ent as usize * EC + r.field as usize;
                let p = self.m.ec[k] as usize;
                let v = self.acval(cx.e_c[r.field as usize][p], 1, r.v, ent, 0)?;
                self.recs[i].v = v;
                self.m.ec[k] = v as u8;
            }
            K_PCF => {
                let k = (r.ent as usize - 1024) * PSN + r.field as usize;
                let p = self.m.pc[k] as usize;
                let v = self.acval(cx.tag[r.tag as usize].c[r.idx as usize][p], 1, r.v, ent, 0)?;
                self.recs[i].v = v;
                self.m.pc[k] = v as u8;
            }
            K_FZERO => {
                self.m.ef[r.ent as usize * EC + r.field as usize] = 0;
            }
            K_PSBEGIN => {
                let sb = (r.ent as usize - 1024) * PSN;
                self.m.ps_of[sb..sb + PSN].copy_from_slice(&self.m.pf[sb..sb + PSN]);
                self.m.ps_ov[sb..sb + PSN].copy_from_slice(&self.m.pv[sb..sb + PSN]);
            }
            K_IZERO => {
                self.m.ev[r.ent as usize * EC + r.field as usize] = Slot::set(0);
            }
            K_TRUNC if self.trunc_defer(&r) => {
                self.group_add(ent, i)?;
            }
            K_TRUNC => {
                let s = Self::rec_fl(&r);
                let (has, now) = self.rec_now(&r);
                let mut p: u32 = 4096;
                let x = f32b(self.m.fv(s)) as f64;
                if x == x && x.abs() < 4096.0 && x == (x as i64) as f64 {
                    p = ((x as i64) + 4096) as u32;
                }
                let v = self.acpred(r.ctx as usize, FLOAT_INT_BITS, r.v, p, ent, 0)?;
                self.recs[i].v = v;
                self.m.fl_store(s, fbits(((v as i32) - 4096) as f32), has, now);
            }
            K_FLOAT => {
                let s = Self::rec_fl(&r);
                let (gctx, actx) = if r.ent < 1024 {
                    (cx.e_G[r.field as usize], cx.e_A[r.field as usize])
                } else {
                    (cx.TG[r.tag as usize][r.idx as usize], cx.TA[r.tag as usize][r.idx as usize])
                };
                let mut gp: i32 = 0;
                let mut idx: i32 = 0;
                if !grid_idx(self.m.fv(s), &mut gp) {
                    gp = 0;
                }
                let g = if dec { 0 } else { grid_idx(r.v, &mut idx) as u32 };
                let g = self.acval(gctx, 1, g, ent, 0)?;
                if g != 0 {
                    let z = if dec { 0 } else { zig((idx.wrapping_sub(gp) as u32) & 0xFFFF, 16) };
                    let z = self.acval(actx, 16, z, ent, 0)?;
                    let mut v = r.v;
                    if dec {
                        idx = wrap16(gp.wrapping_add(unzig(z, 16) as i32));
                        v = fbits((idx as f64 * (360.0 / 65536.0)) as f32);
                        self.recs[i].v = v;
                    }
                    let (has, now) = self.rec_now(&r);
                    self.m.fl_store(s, v, has, now);
                    self.recs[i].done = 1;
                } else {
                    self.group_add(ent, i)?;
                }
            }
            K_TRTIME => {
                let num = r.ent as usize;
                let mut p = self.m.evv(num, 0).v;
                if self.m.ev0t[num].has != 0 && self.m.s_time.has != 0 {
                    p = p.wrapping_add(self.m.s_time.v.wrapping_sub(self.m.ev0t[num].v));
                }
                let v = self.acpred(r.ctx as usize, 32, r.v, p, num as i32, 0)?;
                self.recs[i].v = v;
                self.m.ev[num * EC] = Slot::set(v);
                self.m.ev0t[num] = Slot { v: self.m.s_time.v, has: self.m.s_time.has };
            }
            K_EINT => {
                let k = r.ent as usize * EC + r.field as usize;
                let v = self.acpred(r.ctx as usize, r.n as u32, r.v, self.m.ev[k].v, ent, 0)?;
                self.recs[i].v = v;
                self.m.ev[k] = Slot::set(v);
            }
            K_PINT => {
                let k = (r.ent as usize - 1024) * PSN + r.field as usize;
                let v = self.acpred(r.ctx as usize, r.n as u32, r.v, self.m.pv[k].v, ent, 0)?;
                self.recs[i].v = v;
                self.m.pv[k] = Slot::set(v);
            }
            K_PARR => {
                let k = (r.ent as usize - 1024) * 64 + (r.field as usize / 16) * 16 + r.field as usize % 16;
                let v = self.acpred(r.ctx as usize, r.n as u32, r.v, self.m.parr[k].v, ent, 0)?;
                self.recs[i].v = v;
                self.m.parr[k] = Slot::set(v);
            }
            K_ENTBEGIN => {
                self.new_group(ent)?;
            }
            K_SNAPEND => {
                self.m.snap_end = true;
            }
            _ => {}
        }
        Ok(())
    }

    /* ---------------------------------------------------------------- phase 2 */

    fn code_float_default(&mut self, ri: usize) -> Res<()> {
        let cx = self.cx;
        let r = self.recs[ri];
        if r.kind == K_TRUNC {
            /* a deferred integer velocity the physics did not take (model 4 item 5) */
            let p = self.trunc_pred(ri);
            self.code_trunc_with(ri, p, r.ctx as usize, 0)?;
            self.recs[ri].done = 1;
            return Ok(());
        }
        let s = Self::rec_fl(&r);
        let (has, now) = self.rec_now(&r);
        let (vi, isv, bi, fctx);
        let (vel, pos);
        if r.ent < 1024 {
            let f = r.field as usize;
            vi = ENT_EXTRAP[f];
            isv = cx.ent_isvel[f];
            bi = cx.ent_posof[f];
            fctx = cx.e_F[f];
            let b = r.ent as usize * EC;
            vel = if vi >= 0 { Some(Fl::E(b + vi as usize)) } else { None };
            pos = if bi >= 0 { Some(Fl::E(b + bi as usize)) } else { None };
        } else {
            let f = r.field as usize;
            let b = (r.ent as usize - 1024) * PSN;
            vi = PS_EXTRAP[f];
            isv = cx.ps_isvel[f];
            bi = cx.ps_posof[f];
            fctx = cx.tag[r.tag as usize].F[r.idx as usize];
            vel = if vi >= 0 { Some(Fl::P(b + vi as usize)) } else { None };
            pos = if bi >= 0 { Some(Fl::P(b + bi as usize)) } else { None };
        }
        let pred = self.m.float_pred2(s, vel, isv, has, now);
        let hint = self.m.vel_hint2(pos, pred, has, now);
        let v = self.acfloat(fctx, r.v, pred, r.ent as i32, hint)?;
        self.recs[ri].v = v;
        self.m.fl_store(s, v, has, now);
        self.recs[ri].done = 1;
        Ok(())
    }

    /// a float with a given prediction and context
    fn code_float_with(&mut self, ri: usize, pred: u32, ctx: usize, hint: i32) -> Res<()> {
        let r = self.recs[ri];
        let s = Self::rec_fl(&r);
        let (has, now) = self.rec_now(&r);
        let v = self.acfloat(ctx, r.v, pred, r.ent as i32, hint)?;
        self.recs[ri].v = v;
        self.m.fl_store(s, v, has, now);
        self.recs[ri].done = 1;
        Ok(())
    }

    fn grp_find(&self, gi: usize, field: usize) -> Option<usize> {
        for &ri in &self.groups[gi].r {
            let r = &self.recs[ri as usize];
            if r.field as usize == field && r.done == 0 {
                return Some(ri as usize);
            }
        }
        None
    }

    fn code_rest_default(&mut self, gi: usize) -> Res<()> {
        for k in 0..self.groups[gi].r.len() {
            let ri = self.groups[gi].r[k] as usize;
            if self.recs[ri].done == 0 {
                self.code_float_default(ri)?;
            }
        }
        Ok(())
    }

    /// players: pmove-style velocity, then position along the simulated path
    fn process_player(&mut self, gi: usize) -> Res<()> {
        let num = self.groups[gi].ent as usize;
        let b = num * EC;
        let g = &self.groups[gi];
        let mut of = [0u32; 6];
        for (k, &f) in BODY_E.iter().enumerate() {
            of[k] = g.of[f];
        }
        let body = Body {
            ph: num,
            fl: BODY_E.map(|f| Fl::E(b + f)),
            of,
            oyaw: g.of[I_YAW],
            nyaw: Fl::E(b + I_YAW),
            ot: g.ov[I_T],
            g0: g.ov[I_GND].v != 1023,
            ps: None,
        };
        self.phys_body(gi, &body)
    }

    /// model 4 item 4: the recorder's own playerstate (not following anyone) through the same
    /// physics as players, with its speed, gravity, ground and movementDir read directly
    fn process_ps_phys(&mut self, gi: usize, sl: usize) -> Res<()> {
        let sb = sl * PSN;
        let mut of = [0u32; 6];
        for (k, &f) in BODY_P.iter().enumerate() {
            of[k] = self.m.ps_of[sb + f];
        }
        let body = Body {
            ph: 1024 + sl,
            fl: BODY_P.map(|f| Fl::P(sb + f)),
            of,
            oyaw: self.m.ps_of[sb + PS_YAW],
            nyaw: Fl::P(sb + PS_YAW),
            ot: self.m.ps_ov[sb + PS_COMMANDTIME],
            g0: self.m.ps_ov[sb + PS_GROUND].v != 1023,
            ps: Some(sb),
        };
        self.phys_body(gi, &body)
    }

    /// a physics-coded float (or, model 4 item 5, an integer velocity) with a prediction
    fn code_phys(&mut self, ri: usize, pred: u32, ctx: usize, hint: i32) -> Res<()> {
        if self.recs[ri].kind == K_TRUNC {
            let x = f32b(pred) as f64;
            let p = if x.abs() < 4095.5 { ((x + 0.5).floor() as i64 + 4096) as u32 } else { self.trunc_pred(ri) };
            let tctx = self.cx.trunc_tw[ctx] as usize;
            self.code_trunc_with(ri, p, tctx, hint)?;
            self.recs[ri].done = 1;
            return Ok(());
        }
        self.code_float_with(ri, pred, ctx, hint)
    }

    /// K_TRUNC's own prediction: the current value when it is a small integer
    fn trunc_pred(&self, ri: usize) -> u32 {
        let s = Self::rec_fl(&self.recs[ri]);
        let x = f32b(self.m.fv(s)) as f64;
        if x == x && x.abs() < 4096.0 && x == (x as i64) as f64 {
            ((x as i64) + 4096) as u32
        } else {
            4096
        }
    }

    /// code a K_TRUNC record against prediction p and store its value
    fn code_trunc_with(&mut self, ri: usize, p: u32, ctx: usize, hint: i32) -> Res<()> {
        let r = self.recs[ri];
        let s = Self::rec_fl(&r);
        let (has, now) = self.rec_now(&r);
        let v = self.acpred(ctx, FLOAT_INT_BITS, r.v, p, r.ent as i32, hint)?;
        self.recs[ri].v = v;
        self.m.fl_store(s, fbits(((v as i32) - 4096) as f32), has, now);
        Ok(())
    }

    /// does phase 1 leave this K_TRUNC record to the physics (model 4 item 5)?
    fn trunc_defer(&self, r: &Rec) -> bool {
        if !self.cfg.trunc_phys {
            return false;
        }
        let f = r.field as usize;
        if r.ent < 1024 {
            (f == I_VX || f == I_VY || f == I_VZ) && self.m.evv(r.ent as usize, I_ETYPE).v == 1
        } else {
            self.cfg.ps_phys && r.ent == 1024 && self.m.follow < 0 && (f == PS_VX || f == PS_VY || f == PS_VZ)
        }
    }

    fn phys_body(&mut self, gi: usize, bd: &Body) -> Res<()> {
        let cx = self.cx;
        let (phc, phcc) = if bd.ps.is_some() { (&cx.ph_pc, &cx.ph_pcc) } else { (&cx.ph_c, &cx.ph_cc) };
        let fields = if bd.ps.is_some() { BODY_P } else { BODY_E };
        let num = bd.ph;
        let r_vx = self.grp_find(gi, fields[VX]);
        let r_vy = self.grp_find(gi, fields[VY]);
        let r_vz = self.grp_find(gi, fields[VZ]);
        let r_px = self.grp_find(gi, fields[PX]);
        let r_py = self.grp_find(gi, fields[PY]);
        let r_pz = self.grp_find(gi, fields[PZ]);
        /* everything but the six physics fields first, so their new values are known */
        for k in 0..self.groups[gi].r.len() {
            let ri = self.groups[gi].r[k] as usize;
            if self.recs[ri].done != 0 {
                continue;
            }
            let s = Some(ri);
            if s == r_vz || s == r_vx || s == r_vy || s == r_px || s == r_py || s == r_pz {
                continue;
            }
            self.code_float_default(ri)?;
        }
        let of = bd.of;
        let fl = bd.fl;
        let ov_t = bd.ot;
        let (nt, g1, md, spd, grav) = match bd.ps {
            None => {
                let b = num * EC;
                (
                    self.m.ev[b + I_T],
                    self.m.ev[b + I_GND].v != 1023,
                    f32b(self.m.ef[b + I_MD]) as f64,
                    f32b(self.m.ef[b + I_SPEED]) as f64,
                    None,
                )
            }
            Some(sb) => (
                self.m.pv[sb + PS_COMMANDTIME],
                self.m.pv[sb + PS_GROUND].v != 1023,
                self.m.pv[sb + PS_MOVEDIR].v as f64,
                f32b(self.m.pf[sb + PS_SPEED]) as f64,
                Some(self.m.pv[sb + PS_GRAVITY].v as u16 as i16 as f64),
            ),
        };
        if ov_t.has == 0 || nt.has == 0 {
            self.m.phe[num].pv_has = 0;
            return self.code_rest_default(gi);
        }
        let dti: i64 = nt.v as i64 - ov_t.v as i64;
        let ovx = f32b(of[VX]) as f64;
        let ovy = f32b(of[VY]) as f64;
        let ovz = f32b(of[VZ]) as f64;
        if dti <= 0 || dti > 200 {
            let p = &mut self.m.phe[num];
            p.pvx = ovx;
            p.pvy = ovy;
            p.pvz = ovz;
            p.pvt = ov_t.v as i64;
            p.pv_has = 0;
            return self.code_rest_default(gi);
        }
        let dtms = dti as f64;
        let dt = dtms / 1000.0;
        let g0 = bd.g0;
        let reg: usize = if g0 && g1 {
            0
        } else if !g0 && !g1 {
            1
        } else {
            2
        };
        let (mut ax, mut ay, mut az) = (0.0f64, 0.0f64, 0.0f64);
        {
            let p = &self.m.phe[num];
            if p.pv_has != 0 {
                let d0: i64 = ov_t.v as i64 - p.pvt;
                if d0 > 0 && d0 <= 200 {
                    ax = (ovx - p.pvx) / (d0 as f64 / 1000.0);
                    ay = (ovy - p.pvy) / (d0 as f64 / 1000.0);
                    az = (ovz - p.pvz) / (d0 as f64 / 1000.0);
                }
            }
        }
        /* vz */
        let gravity = grav.unwrap_or(self.m.ph_g);
        if let Some(r) = r_vz {
            let p = if reg == 1 { ovz - gravity * dt } else { ovz + az * dt };
            self.code_phys(r, to_f32(p, of[VZ]), phc[4][reg], 1 + reg as i32)?;
        }
        let nvz = f32b(self.m.fv(fl[VZ])) as f64;
        if reg == 1 && grav.is_none() {
            let gg = -(nvz - ovz) / dt;
            let gr = (gg + 0.5).floor();
            if gr >= 100.0 && gr <= 2000.0 && (gg - gr).abs() < 0.01 {
                self.m.ph_g = gr;
            }
        }
        /* horizontal velocity */
        let y0 = f32b(bd.oyaw) as f64;
        let y1 = f32b(self.m.fv(bd.nyaw)) as f64;
        let mut bs = 0usize;
        for s in 1..NSTEP {
            if self.m.phe[num].ema[s] < self.m.phe[num].ema[bs] {
                bs = s;
            }
        }
        let mut hh = [[SimRes::default(); NHYP]; NSTEP];
        for s in 0..NSTEP {
            hh[s][0] = ph_sim(ovx, ovy, y0, y1, md, spd, dtms, true, STEPS[s], true);
            hh[s][1] = ph_sim(ovx, ovy, y0, y1, md, spd, dtms, false, STEPS[s], true);
            hh[s][2] = ph_sim(ovx, ovy, y0, y1, md, spd, dtms, true, STEPS[s], false);
            hh[s][3] = SimRes { vx: ovx, vy: ovy, dx: ovx * dt, dy: ovy * dt };
            let bx = ovx + ax * dt;
            let by = ovy + ay * dt;
            hh[s][4] = SimRes { vx: bx, vy: by, dx: (ovx + bx) / 2.0 * dt, dy: (ovy + by) / 2.0 * dt };
        }
        let h = self.m.phe[num].besth[reg] as usize;
        let c = hh[bs][h];
        {
            let (mut tx, mut ty) = (0.0f64, 0.0f64);
            if h <= 1 {
                let dyaw = (y1 - y0 + 540.0) % 360.0 - 180.0;
                let ang = (y0 + dyaw / 2.0 + md * 45.0) * DEG;
                tx = -d_sin(ang);
                ty = d_cos(ang);
            } else if h == 2 {
                let sp = (ovx * ovx + ovy * ovy).sqrt();
                if sp > 1.0 {
                    tx = ovx / sp;
                    ty = ovy / sp;
                }
            }
            let xfirst = tx.abs() >= ty.abs();
            let alt = match h {
                0 => 2,
                1 => 3,
                2 => 0,
                3 => 1,
                _ => {
                    if reg == 0 {
                        0
                    } else {
                        1
                    }
                }
            };
            let dvg = orddist(to_f32(c.vx, 0), to_f32(hh[bs][alt].vx, 0)) | orddist(to_f32(c.vy, 0), to_f32(hh[bs][alt].vy, 0));
            let mut hint = 8 + (reg as i32 * NHYP as i32 + h as i32) * 6 + (bitlen32(dvg) + 5) / 6;
            let px = to_f32(c.vx, of[VX]);
            let py = to_f32(c.vy, of[VY]);
            let cang = (y1 + md * 45.0) * DEG;
            let cwx = d_cos(cang);
            let cwy = d_sin(cang);
            let cxfirst = cwy.abs() >= cwx.abs();
            if self.m.phe[num].clamp[reg] != 0 && r_vx.is_some() && r_vy.is_some() {
                let (rvx, rvy) = (r_vx.unwrap(), r_vy.unwrap());
                hint = 250 + reg as i32;
                if cxfirst {
                    self.code_phys(rvx, px, phc[0][reg], hint)?;
                    let nvx_ = f32b(self.m.fv(fl[VX])) as f64;
                    self.code_phys(rvy, to_f32((spd - nvx_ * cwx) / cwy, py), phcc[reg], hint)?;
                } else {
                    self.code_phys(rvy, py, phc[0][reg], hint)?;
                    let nvy_ = f32b(self.m.fv(fl[VY])) as f64;
                    self.code_phys(rvx, to_f32((spd - nvy_ * cwy) / cwx, px), phcc[reg], hint)?;
                }
            } else if (tx == 0.0 && ty == 0.0) || r_vx.is_none() || r_vy.is_none() {
                if let Some(r) = r_vx {
                    self.code_phys(r, px, phc[2][reg], hint)?;
                }
                if let Some(r) = r_vy {
                    self.code_phys(r, py, phc[3][reg], hint)?;
                }
            } else if xfirst {
                let (rvx, rvy) = (r_vx.unwrap(), r_vy.unwrap());
                self.code_phys(rvx, px, phc[0][reg], hint)?;
                let rx = f32b(self.m.fv(fl[VX])) as f64 - f32b(px) as f64;
                self.code_phys(rvy, to_f32(c.vy + rx * ty / tx, py), phc[1][reg], hint)?;
            } else {
                let (rvx, rvy) = (r_vx.unwrap(), r_vy.unwrap());
                self.code_phys(rvy, py, phc[0][reg], hint)?;
                let ry = f32b(self.m.fv(fl[VY])) as f64 - f32b(py) as f64;
                self.code_phys(rvx, to_f32(c.vx + ry * tx / ty, px), phc[1][reg], hint)?;
            }
        }
        let nfx = self.m.fv(fl[VX]);
        let nfy = self.m.fv(fl[VY]);
        let nvx = f32b(nfx) as f64;
        let nvy = f32b(nfy) as f64;
        {
            let cang = (y1 + md * 45.0) * DEG;
            let cwx = d_cos(cang);
            let cwy = d_sin(cang);
            let e = if cwy.abs() >= cwx.abs() {
                orddist(nfy, to_f32((spd - nvx * cwx) / cwy, 0))
            } else {
                orddist(nfx, to_f32((spd - nvy * cwy) / cwx, 0))
            };
            self.m.phe[num].clamp[reg] = (bitlen32(e) <= 5) as i32;
        }
        let mut herr = [[0.0f64; NHYP]; NSTEP];
        let (ofx, ofy) = (of[VX], of[VY]);
        for s in 0..NSTEP {
            for k in 0..NHYP {
                herr[s][k] = (bitlen32(orddist(nfx, to_f32(hh[s][k].vx, ofx)))
                    + bitlen32(orddist(nfy, to_f32(hh[s][k].vy, ofy)))) as f64;
            }
        }
        let mut bh = 0usize;
        for k in 1..NHYP {
            if herr[bs][k] < herr[bs][bh] {
                bh = k;
            }
        }
        /* position */
        {
            let bb = hh[bs][bh];
            let opx = f32b(of[PX]) as f64;
            let opy = f32b(of[PY]) as f64;
            let opz = f32b(of[PZ]) as f64;
            let he = herr[bs][bh];
            let ph_hint = 100 + reg as i32 * 8 + (if he / 8.0 > 7.0 { 7.0 } else { he / 8.0 }) as i32;
            if let Some(r) = r_px {
                let p = to_f32(opx + bb.dx + (nvx - bb.vx) * dt / 2.0, of[PX]);
                self.code_phys(r, p, phc[5][reg], ph_hint)?;
            }
            if let Some(r) = r_py {
                let p = to_f32(opy + bb.dy + (nvy - bb.vy) * dt / 2.0, of[PY]);
                self.code_phys(r, p, phc[6][reg], ph_hint)?;
            }
            let pz = if reg == 0 && nvz == 0.0 && ovz == 0.0 { opz } else { opz + (ovz + nvz) / 2.0 * dt };
            if let Some(r) = r_pz {
                let p = to_f32(pz, of[PZ]);
                self.code_phys(r, p, phc[7][reg], ph_hint)?;
            }
        }
        let p = &mut self.m.phe[num];
        for s in 0..NSTEP {
            let mut m = herr[s][0];
            for k in 1..3 {
                if herr[s][k] < m {
                    m = herr[s][k];
                }
            }
            p.ema[s] += (m - p.ema[s]) * 0.05;
        }
        p.besth[reg] = bh as i32;
        p.pvx = ovx;
        p.pvy = ovy;
        p.pvz = ovz;
        p.pvt = ov_t.v as i64;
        p.pv_has = 1;
        self.code_rest_default(gi)
    }

    /// other entities: positions that copy the playerstate origin or a player's position
    fn process_other(&mut self, gi: usize) -> Res<()> {
        let cx = self.cx;
        let num = self.groups[gi].ent as usize;
        let psx = self.m.pf[2];
        let psy = self.m.pf[1];
        let psz = self.cfg.pred_bits(f32b(self.m.pf[5]) + (self.m.pv[PS_VIEWHEIGHT_NAME].v as u8 as i8) as f32);
        let mut k: i32 = self.m.o2k[num] as i32 - 1;
        for j in 0..self.groups[gi].r.len() {
            let ri = self.groups[gi].r[j] as usize;
            if self.recs[ri].done != 0 {
                continue;
            }
            let f = self.recs[ri].field as usize;
            let pm = self.m.psmatch[num] != 0;
            if pm && f == I_PX {
                self.code_float_with(ri, psx, cx.ph_ci[0], 0)?;
            } else if pm && f == I_PY {
                self.code_float_with(ri, psy, cx.ph_ci[1], 0)?;
            } else if pm && f == I_PZ {
                self.code_float_with(ri, psz, cx.ph_ci[2], 0)?;
            } else if k >= 0 && f == I_O2X {
                let p = self.m.efv(k as usize, I_PX);
                self.code_float_with(ri, p, cx.ph_ci[3], 0)?;
            } else if k >= 0 && f == I_O2Y {
                let p = self.m.efv(k as usize, I_PY);
                self.code_float_with(ri, p, cx.ph_ci[4], 0)?;
            } else if k >= 0 && f == I_O2Z {
                let p = self.cfg.pred_bits(f32b(self.m.efv(k as usize, I_PZ)) + self.m.o2off[num]);
                self.code_float_with(ri, p, cx.ph_ci[5], 0)?;
            } else if let Some(src) = self.o2copy_src(gi, f) {
                /* model 4: origin / origin2 that matched pos.trBase last frame copy it */
                let p = self.m.ef[num * EC + src];
                self.code_float_with(ri, p, cx.e_F[f], 1)?;
            } else {
                self.code_float_default(ri)?;
            }
        }
        let m = &mut self.m;
        let nf = |m: &M2, i: usize| m.ef[num * EC + i];
        m.psmatch[num] = (nf(m, I_PX) == psx && nf(m, I_PY) == psy && psx != 0) as u8;
        if nf(m, I_O2X) != 0
            && (k < 0 || m.efv(k as usize, I_PX) != nf(m, I_O2X) || m.efv(k as usize, I_PY) != nf(m, I_O2Y))
        {
            k = -1;
            for j in 0..32 {
                if m.evv(j, I_ETYPE).v == 1 && m.efv(j, I_PX) == nf(m, I_O2X) && m.efv(j, I_PY) == nf(m, I_O2Y) {
                    k = j as i32;
                    break;
                }
            }
        }
        m.o2k[num] = (k + 1) as i16;
        if k >= 0 {
            /* float subtraction, then widened to double for + 0.5 (C: f32 - f32 + 0.5) */
            let d: f32 = f32b(nf(m, I_O2Z)) - f32b(m.efv(k as usize, I_PZ));
            m.o2off[num] = (d as f64 + 0.5).floor() as f32;
        }
        Ok(())
    }

    /// model 4 item 2: the pos.trBase field origin / origin2 field f copies, if it did last frame
    fn o2copy_src(&self, gi: usize, f: usize) -> Option<usize> {
        if !self.cfg.o2copy {
            return None;
        }
        let src = match f {
            11 | I_O2X => I_PX,
            12 | I_O2Y => I_PY,
            13 | I_O2Z => I_PZ,
            _ => return None,
        };
        let of = &self.groups[gi].of;
        if of[f] == of[src] {
            Some(src)
        } else {
            None
        }
    }

    /// playerstate: a spectator's origin copies the followed player's position
    fn process_ps(&mut self, gi: usize) -> Res<()> {
        let cx = self.cx;
        let sl = self.groups[gi].ent - 1024;
        let k = self.m.follow;
        if self.cfg.ps_phys && sl == 0 && k < 0 {
            return self.process_ps_phys(gi, 0);
        }
        for j in 0..self.groups[gi].r.len() {
            let ri = self.groups[gi].r[j] as usize;
            if self.recs[ri].done != 0 {
                continue;
            }
            let f = self.recs[ri].field;
            if sl == 0 && k >= 0 && f == 2 {
                let p = self.m.efv(k as usize, I_PX);
                self.code_float_with(ri, p, cx.ph_cp[0], 0)?;
            } else if sl == 0 && k >= 0 && f == 1 {
                let p = self.m.efv(k as usize, I_PY);
                self.code_float_with(ri, p, cx.ph_cp[1], 0)?;
            } else if sl == 0 && k >= 0 && f == 5 {
                let p = self.m.efv(k as usize, I_PZ);
                self.code_float_with(ri, p, cx.ph_cp[2], 0)?;
            } else {
                self.code_float_default(ri)?;
            }
        }
        Ok(())
    }

    fn follow_update(&mut self) {
        let m = &mut self.m;
        let mut k = m.follow;
        if k < 0 || m.efv(k as usize, I_PX) != m.pf[2] || m.efv(k as usize, I_PY) != m.pf[1] {
            k = -1;
            for j in 0..32 {
                if m.evv(j, I_ETYPE).v == 1 && m.efv(j, I_PX) == m.pf[2] && m.efv(j, I_PY) == m.pf[1] {
                    k = j as i32;
                    break;
                }
            }
        }
        m.follow = k;
    }

    fn m2_p2(&mut self) -> Res<()> {
        for i in 0..self.ngrp {
            let e = self.groups[i].ent;
            if e < 1024 && self.m.evv(e as usize, I_ETYPE).v == 1 {
                self.process_player(i)?;
            }
        }
        for sl in 0..2 {
            for i in 0..self.ngrp {
                if self.groups[i].ent == 1024 + sl {
                    self.process_ps(i)?;
                }
            }
        }
        if self.m.snap_end {
            self.follow_update();
        }
        for i in 0..self.ngrp {
            let e = self.groups[i].ent;
            if e < 1024 && self.m.evv(e as usize, I_ETYPE).v != 1 {
                self.process_other(i)?;
            }
        }
        self.m.snap_end = false;
        Ok(())
    }

    fn msg_begin(&mut self) {
        self.recs.clear();
        self.nentbegin = 0;
        self.msgbits = 0;
        self.ngrp = 0;
        self.grp_of = [-1; 1026];
    }

    /* ---------------------------------------------------------------- pack / unpack */

    /// encoder pre-pass: parse every message once to find the enck keys and where they are
    fn prescan_keys(&mut self, data: &'a [u8], pad: &'a [u8]) {
        self.keys.clear();
        self.enck_at.clear();
        self.enck_key.clear();
        let size = data.len();
        let mut pos = 0usize;
        let mut idx: i64 = -1;
        let mut s: Vec<u8> = Vec::with_capacity(1100);
        let mut open = false;
        let c_str = self.cx.c_str as u16;
        while pos + 8 <= size {
            let seq = rd32(&data[pos..]) as i32;
            let ln = rd32(&data[pos + 4..]) as i32;
            if ln < 0 || pos + 8 + ln as usize > size {
                break;
            }
            let ln = ln as usize;
            self.rd = BReader { d: &pad[pos + 8..], n: ln * 8, pos: 0 };
            self.p2.seq = seq as i64;
            self.msg_begin();
            self.packing = true;
            /* model 5: a message over the engine's limit is stored raw (same rule in the
            key pre-scan, so command positions agree) */
            let ok = (!self.cfg.msg_cap || ln <= MAX_MSGLEN) && self.try_parse2();
            self.packing = false;
            pos += 8 + ln;
            if !ok {
                continue;
            }
            for i in 0..self.recs.len() {
                let r = self.recs[i];
                if r.kind == K_STRBEGIN && r.ctx == c_str {
                    if open {
                        let ss = std::mem::take(&mut s);
                        self.scan_string(&ss, idx);
                        s = ss;
                    }
                    idx += 1;
                    s.clear();
                    open = true;
                } else if r.kind == K_TEXT && r.ctx == c_str && r.v != 0 && s.len() < 1100 {
                    s.push(r.v as u8);
                }
            }
            if open {
                let ss = std::mem::take(&mut s);
                self.scan_string(&ss, idx);
                s = ss;
            }
            open = false;
        }
        self.p2 = P2::default();
    }

    /// encoder: AC stream into ac.out, text/raw bytes into bout
    fn pack2_body(&mut self, data: &'a [u8], pad: &'a [u8], st: &mut Stats) -> Res<()> {
        let cx = self.cx;
        *st = Stats::default();
        let size = data.len();
        let mut pos = 0usize;
        let mut prev_seq: i32 = 0;
        self.bout.clear();
        while pos + 8 <= size {
            let seq = rd32(&data[pos..]) as i32;
            let ln = rd32(&data[pos + 4..]) as i32;
            if ln < 0 || pos + 8 + ln as usize > size {
                break;
            }
            let ln = ln as usize;
            self.rd = BReader { d: &pad[pos + 8..], n: ln * 8, pos: 0 };
            self.p2.seq = seq as i64;
            self.msg_begin();
            self.packing = true;
            /* model 5: a message over the engine's limit is stored raw (same rule in the
            key pre-scan, so command positions agree) */
            let ok = (!self.cfg.msg_cap || ln <= MAX_MSGLEN) && self.try_parse2();
            self.packing = false;
            self.acval(cx.M_KIND, 8, if ok { 0 } else { 1 }, -1, 0)?;
            self.acpred(cx.M_SEQ, 32, seq as u32, (prev_seq as u32).wrapping_add(1), -1, 0)?;
            prev_seq = seq;
            if !ok {
                self.acval(cx.M_RAWLEN, 32, ln as u32, -1, 0)?;
                self.bout.extend_from_slice(&data[pos + 8..pos + 8 + ln]);
                st.raw += 1;
                pos += 8 + ln;
                continue;
            }
            for i in 0..self.recs.len() {
                self.m2_p1(i)?;
            }
            self.m2_p2()?;
            let mut tail = self.rd.n - self.rd.pos;
            st.parsed += 1;
            st.tail_bytes += (tail / 8) as i64;
            self.acval(cx.M_TAILN, 32, tail as u32, -1, 0)?;
            while tail > 0 {
                let k = if tail < 24 { tail as u32 } else { 24 };
                let v = self.rd.raw(k)?;
                self.acval(cx.M_TAIL, k, v, -1, 0)?;
                tail -= k as usize;
            }
            pos += 8 + ln;
        }
        self.acval(cx.M_KIND, 8, 2, -1, 0)?;
        self.bout.extend_from_slice(&data[pos..]);
        self.ac.flush();
        Ok(())
    }

    fn unpack2_body(&mut self, out: &mut Sink, size: u64) -> Res<()> {
        let cx = self.cx;
        let mut prev_seq: i32 = 0;
        let mut w = BWriter::default();
        let room = |out: &Sink| size.saturating_sub(out.len());
        loop {
            let kind = self.acval(cx.M_KIND, 8, 0, -1, 0)?;
            if kind == 2 {
                break;
            }
            if kind > 1 {
                bail!("bad message kind");
            }
            let seq = self.acpred(cx.M_SEQ, 32, 0, (prev_seq as u32).wrapping_add(1), -1, 0)? as i32;
            prev_seq = seq;
            /* damaged-file check: every message needs 8 header bytes of the budget */
            if room(out) < 8 {
                bail!("output larger than recorded size");
            }
            if kind == 1 {
                let n = self.acval(cx.M_RAWLEN, 32, 0, -1, 0)?;
                if n as u64 > room(out) - 8 {
                    bail!("output larger than recorded size");
                }
                out.put_u32(seq as u32)?;
                out.put_u32(n)?;
                if !self.src.copy_to(out, n as u64)? {
                    bail!("byte stream exhausted");
                }
            } else {
                self.p2.seq = seq as i64;
                self.msg_begin();
                self.parse_message2()?;
                self.m2_p2()?;
                w.reset();
                for r in &self.recs {
                    if r.n != 0 {
                        w.write(r.n as u32, r.v);
                    }
                }
                if w.out.len() as u64 > room(out) - 8 {
                    bail!("output larger than recorded size");
                }
                let mut tail = self.acval(cx.M_TAILN, 32, 0, -1, 0)?;
                let cap = if self.cfg.msg_cap { (MAX_MSGLEN * 8).saturating_sub(self.msgbits) as u64 } else { 1 << 27 };
                if tail as u64 > cap || tail as u64 > (room(out) - 8 - w.out.len() as u64).saturating_mul(8).saturating_add(7) {
                    bail!("bad tail");
                }
                while tail > 0 {
                    let k = if tail < 24 { tail } else { 24 };
                    let v = self.acval(cx.M_TAIL, k, 0, -1, 0)?;
                    w.raw(v, k);
                    tail -= k;
                }
                if w.nacc != 0 {
                    bail!("unaligned message end");
                }
                out.put_u32(seq as u32)?;
                out.put_u32(w.out.len() as u32)?;
                out.put(&w.out)?;
            }
            if out.len() > size {
                bail!("output larger than recorded size");
            }
        }
        /* the trailer is the rest of the byte stream, which must then end exactly */
        let r = room(out);
        self.src.copy_rest(out, r)
    }
}

/* ------------------------------------------------------------------ helpers */

#[derive(Clone, Copy, Default)]
struct SimRes {
    vx: f64,
    vy: f64,
    dx: f64,
    dy: f64,
}

#[allow(clippy::too_many_arguments)]
fn ph_sim(vx: f64, vy: f64, y0: f64, y1: f64, md: f64, spd: f64, dtms: f64, ground: bool, step: f64, keys: bool) -> SimRes {
    /* dtms is in (0, 200] and step >= 3.5, so the cast is in range */
    let mut n = (dtms / step + 0.5).floor() as i32;
    if n < 1 {
        n = 1;
    }
    if n > 64 {
        n = 64;
    }
    let nf = n as f64;
    let ft = dtms / nf / 1000.0;
    let dyaw = (y1 - y0 + 540.0) % 360.0 - 180.0;
    let mut r = SimRes { vx, vy, dx: 0.0, dy: 0.0 };
    for k in 0..n {
        if ground {
            let sp = (r.vx * r.vx + r.vy * r.vy).sqrt();
            if sp < 1.0 {
                r.vx = 0.0;
                r.vy = 0.0;
            } else {
                let ctl = if sp < 100.0 { 100.0 } else { sp };
                let mut ns = sp - ctl * 6.0 * ft;
                if ns < 0.0 {
                    ns = 0.0;
                }
                ns /= sp;
                r.vx *= ns;
                r.vy *= ns;
            }
        }
        if keys {
            let ang = (y0 + dyaw * (k + 1) as f64 / nf + md * 45.0) * DEG;
            let wx = d_cos(ang);
            let wy = d_sin(ang);
            let add = spd - (r.vx * wx + r.vy * wy);
            if add > 0.0 {
                let mut a = (if ground { 10.0 } else { 1.0 }) * ft * spd;
                if a > add {
                    a = add;
                }
                r.vx += a * wx;
                r.vy += a * wy;
            }
        }
        r.dx += r.vx * ft;
        r.dy += r.vy * ft;
    }
    r
}

fn chacha20_xor(buf: &mut [u8], key: &[u8; 32], nonce: u64, mut ctr: u64) {
    let mut k = [0u32; 8];
    for i in 0..8 {
        k[i] = rd32(&key[4 * i..]);
    }
    let n = buf.len();
    let mut off = 0usize;
    while off < n {
        let mut st = [0u32; 16];
        st[0] = 0x61707865;
        st[1] = 0x3320646e;
        st[2] = 0x79622d32;
        st[3] = 0x6b206574;
        st[4..12].copy_from_slice(&k);
        st[12] = ctr as u32;
        st[13] = (ctr >> 32) as u32;
        st[14] = nonce as u32;
        st[15] = (nonce >> 32) as u32;
        let mut x = st;
        #[inline(always)]
        fn qr(x: &mut [u32; 16], a: usize, b: usize, c: usize, d: usize) {
            x[a] = x[a].wrapping_add(x[b]);
            x[d] ^= x[a];
            x[d] = x[d].rotate_left(16);
            x[c] = x[c].wrapping_add(x[d]);
            x[b] ^= x[c];
            x[b] = x[b].rotate_left(12);
            x[a] = x[a].wrapping_add(x[b]);
            x[d] ^= x[a];
            x[d] = x[d].rotate_left(8);
            x[c] = x[c].wrapping_add(x[d]);
            x[b] ^= x[c];
            x[b] = x[b].rotate_left(7);
        }
        for _ in 0..10 {
            qr(&mut x, 0, 4, 8, 12);
            qr(&mut x, 1, 5, 9, 13);
            qr(&mut x, 2, 6, 10, 14);
            qr(&mut x, 3, 7, 11, 15);
            qr(&mut x, 0, 5, 10, 15);
            qr(&mut x, 1, 6, 11, 12);
            qr(&mut x, 2, 7, 8, 13);
            qr(&mut x, 3, 4, 9, 14);
        }
        for i in 0..16 {
            let w = x[i].wrapping_add(st[i]);
            for b in 0..4 {
                if off + 4 * i + b < n {
                    buf[off + 4 * i + b] ^= (w >> (8 * b)) as u8;
                }
            }
        }
        off += 64;
        ctr = ctr.wrapping_add(1);
    }
}

/// Crypto_Pack7Bit: MSB first, every char 0x80 | 7 bits, last char zero-padded
fn pack7(inp: &[u8], out: &mut [u8]) -> usize {
    let mut acc: u32 = 0;
    let mut bits: i32 = 0;
    let mut o = 0usize;
    for &c in inp {
        acc = (acc << 8) | c as u32;
        bits += 8;
        while bits >= 7 {
            bits -= 7;
            out[o] = (0x80 | ((acc >> bits) & 0x7F)) as u8;
            o += 1;
        }
    }
    if bits > 0 {
        out[o] = (0x80 | ((acc << (7 - bits)) & 0x7F)) as u8;
        o += 1;
    }
    o
}
fn unpack7(inp: &[u8], out: &mut [u8]) -> usize {
    let mut acc: u32 = 0;
    let mut bits: i32 = 0;
    let mut o = 0usize;
    for &c in inp {
        acc = (acc << 7) | (c & 0x7F) as u32;
        bits += 7;
        if bits >= 8 {
            bits -= 8;
            out[o] = (acc >> bits) as u8;
            o += 1;
        }
    }
    o
}

/// "kls -1 -1 encs P S T N \"" or "kls -1 -1 encb P S \"": the string so far, ending in the
/// opening quote. Returns (nonce, counter).
fn spec_header(s: &[u8]) -> Option<(u64, u64)> {
    const PRE: &[u8] = b"kls -1 -1 enc";
    let pl = PRE.len();
    let n = s.len();
    if n < pl + 4 || &s[..pl] != PRE || s[n - 1] != b'"' || s[n - 2] != b' ' {
        return None;
    }
    let kind = s[pl];
    let want = if kind == b's' {
        4
    } else if kind == b'b' {
        2
    } else {
        0
    };
    if want == 0 || s[pl + 1] != b' ' {
        return None;
    }
    let mut v = [0u64; 4];
    let mut p = pl + 2;
    for k in 0..want {
        let mut d = 0;
        while p < n && s[p].is_ascii_digit() && d < 9 {
            v[k] = v[k] * 10 + (s[p] - b'0') as u64;
            p += 1;
            d += 1;
        }
        if d == 0 || p >= n || s[p] != b' ' {
            return None;
        }
        p += 1;
    }
    if p != n - 1 {
        return None;
    }
    if kind == b's' {
        Some((v[2], (v[1] * 4 + v[3]) * 8))
    } else {
        Some((0x5342, v[1] * 13))
    }
}

fn hexval(c: u8) -> i32 {
    match c {
        b'0'..=b'9' => (c - b'0') as i32,
        b'a'..=b'f' => (c - b'a' + 10) as i32,
        b'A'..=b'F' => (c - b'A' + 10) as i32,
        _ => -1,
    }
}

/* ------------------------------------------------------------------ container mode 2 */

/// container mode 2: header | model fp | u8 key count | 32-byte keys | u32 AC length |
/// AC stream | LZMA(text and raw bytes). Err if the encoder hit an internal failure.
pub fn encode_container2(out: &mut Vec<u8>, data: &[u8], st: &mut Stats, fast: bool) -> Res<()> {
    let pad = padded(data);
    let model = write_model();
    let mut v = V2::new(Ac::start_enc(), Cfg::for_model(model));
    v.prescan_keys(data, &pad);
    v.pack2_body(data, &pad, st)?;
    let h = sha256(data);
    out.clear();
    out.extend_from_slice(&MAGIC);
    out.push(2);
    put_u64(out, data.len() as u64);
    out.extend_from_slice(&h);
    out.extend_from_slice(&v2_fp(model));
    out.push(v.keys.len() as u8);
    for k in &v.keys {
        out.extend_from_slice(k);
    }
    put_u32(out, v.ac.out.len() as u32);
    out.extend_from_slice(&v.ac.out);
    let bout = std::mem::take(&mut v.bout);
    drop(v);
    /* model 5: lc 2, pb 0 suit the byte stream (unaligned text; -4,250 B over the 61 test
    demos). The decoder needs no change: LZMA2 carries lc/lp/pb in the stream.
    Models 3 and 4 keep lc 3, pb 2, so model 3 stays byte-identical to the C program. */
    let (lc, pb) = if model >= MODEL5_VERSION { (2, 0) } else { (3, 2) };
    if !lz_encode(out, &bout, lc, pb, fast) {
        bail!("lzma encode failed");
    }
    Ok(())
}

/// Mode 2 body (after the common header). Err carries the reason.
pub fn decode_body2(blob: &[u8], size: u64, out: &mut Sink) -> Result<(), &'static str> {
    let len = blob.len();
    let mut pos = 45usize;
    if len - pos < 12 {
        return Err("truncated");
    }
    let fp = &blob[pos..pos + 8];
    let model = match [MODEL2_VERSION, MODEL4_VERSION, MODEL5_VERSION].into_iter().find(|&m| fp == v2_fp(m)) {
        Some(m) => m,
        None => return Err("packed with a different model version"),
    };
    pos += 8;
    let nkeys = blob[pos] as usize;
    pos += 1;
    if nkeys > MAXKEYS || len - pos < 32 * nkeys + 4 {
        return Err("truncated");
    }
    let mut keys = Vec::with_capacity(nkeys);
    for k in 0..nkeys {
        keys.push(<[u8; 32]>::try_from(&blob[pos + 32 * k..pos + 32 * k + 32]).unwrap());
    }
    pos += 32 * nkeys;
    let acn = rd32(&blob[pos..]) as usize;
    pos += 4;
    if acn > len - pos {
        return Err("truncated");
    }
    /* the byte stream is read on demand as the coder asks for it, so it costs time in
    proportion to what it holds, never memory */
    let src = match ByteSrc::new(&blob[pos + acn..]) {
        Some(b) => b,
        None => return Err("corrupt data"),
    };
    let mut v = V2::new(Ac::start_dec(&blob[pos..pos + acn]), Cfg::for_model(model));
    v.keys = keys;
    v.src = src;
    v.packing = false;
    v.unpack2_body(out, size).map_err(|f| f.0)?;
    /* strict: the decoder reads 4 bytes ahead and the encoder flushes 4, so a complete
    stream ends with every coder byte read and none past the end */
    if v.ac.inpos != v.ac.inp.len() || v.ac.over != 0 {
        return Err("coder stream length does not match its content");
    }
    Ok(())
}
