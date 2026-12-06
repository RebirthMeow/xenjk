//! Format v1 (container mode 0): the client parser's reads, stored as (predicted) values in
//! per-context byte planes. Port of the v1 half of dmpack.c.

use crate::common::*;
use crate::dm26_tables::*;

/* ------------------------------------------------------------------ streams */

/// C: streams_t, indexed ctx * PLANES + plane
pub struct Streams {
    pub s: Vec<Vec<u8>>,
    pub cur: Vec<usize>,
    pub present: Vec<bool>,
}

impl Streams {
    pub fn new() -> Streams {
        let n = MAX_CTX * PLANES;
        Streams { s: vec![Vec::new(); n], cur: vec![0; n], present: vec![false; n] }
    }
    #[inline]
    fn put(&mut self, ctx: usize, n: u32, v: u32) {
        let w = (n + 7) >> 3;
        for b in 0..w as usize {
            self.s[ctx * PLANES + b].push((v >> (8 * b)) as u8);
            self.present[ctx * PLANES + b] = true;
        }
    }
    #[inline]
    fn get(&mut self, ctx: usize, n: u32) -> Res<u32> {
        let w = (n + 7) >> 3;
        let mut v = 0u32;
        for b in 0..w as usize {
            let k = ctx * PLANES + b;
            let c = self.cur[k];
            if c >= self.s[k].len() {
                bail!("stream exhausted");
            }
            v |= (self.s[k][c] as u32) << (8 * b);
            self.cur[k] = c + 1;
        }
        /* a valid file never has bits above n; masking keeps a damaged one from
        steering array indexes before the hash check rejects it */
        Ok(v & maskn(n))
    }
}

/* ------------------------------------------------------------------ parser state */

const EC: usize = ENT_COUNT;
const PSN: usize = PS_NAME_COUNT;

/// C: state_t (flat arrays: [num * ENT_COUNT + i], [sl * PS_NAME_COUNT + name], [sl * 64 + g * 16 + i])
struct St {
    ef: Vec<u32>,
    ev: Vec<Slot>,
    et: Vec<Slot>,
    ec: Vec<u8>,
    pc: Vec<u8>,
    pf: Vec<u32>,
    pft: Vec<Slot>,
    pv: Vec<Slot>,
    parr: Vec<Slot>,
    s_time: Slot,
    m_ack: Slot,
    c_seq: Slot,
    area: [Slot; 256],
    snaps: [Snap; 32],
    snap_msg: i64,
    seq: i64,
}

impl St {
    fn new() -> St {
        St {
            ef: vec![0; MAX_GENTITIES * EC],
            ev: vec![Slot::default(); MAX_GENTITIES * EC],
            et: vec![Slot::default(); MAX_GENTITIES * EC],
            ec: vec![0; MAX_GENTITIES * EC],
            pc: vec![0; 2 * PSN],
            pf: vec![0; 2 * PSN],
            pft: vec![Slot::default(); 2 * PSN],
            pv: vec![Slot::default(); 2 * PSN],
            parr: vec![Slot::default(); 2 * 64],
            s_time: Slot::default(),
            m_ack: Slot::default(),
            c_seq: Slot::default(),
            area: [Slot::default(); 256],
            snaps: [Snap::default(); 32],
            snap_msg: 0,
            seq: 0,
        }
    }
}

/// One journaled write (C: SET + jsave): where, and the old value.
#[derive(Clone, Copy)]
enum J {
    Ec(u32, u8),
    Ef(u32, u32),
    Et(u32, Slot),
    Ev(u32, Slot),
    Pc(u32, u8),
    Pf(u32, u32),
    Pft(u32, Slot),
    Pv(u32, Slot),
    Parr(u32, Slot),
    STime(Slot),
    MAck(Slot),
    CSeq(Slot),
    Area(u32, Slot),
    Snap(u32, Snap),
    SnapMsg(i64),
}

/// A predicted integer slot (C: slot_t *)
#[derive(Clone, Copy)]
enum SlotRef {
    Ev(usize),
    Pv(usize),
    Parr(usize),
    STime,
    MAck,
    CSeq,
    Area(usize),
}

/// The float being read (C: read_float's slot pointers)
#[derive(Clone, Copy)]
enum FTgt {
    Ent { num: usize, i: usize },
    Ps { sl: usize, name: usize },
}

struct P1<'a> {
    cx: &'static Cx,
    packing: bool,
    rd: BReader<'a>,
    pend: Vec<(u16, u8, u32)>,
    s: Streams,
    wr: BWriter,
    st: Box<St>,
    journal: bool,
    j: Vec<J>,
}

impl<'a> P1<'a> {
    fn jsave(&mut self, e: J) {
        if self.journal {
            self.j.push(e);
        }
    }
    fn rollback(&mut self) {
        let st = &mut self.st;
        while let Some(e) = self.j.pop() {
            match e {
                J::Ec(i, v) => st.ec[i as usize] = v,
                J::Ef(i, v) => st.ef[i as usize] = v,
                J::Et(i, v) => st.et[i as usize] = v,
                J::Ev(i, v) => st.ev[i as usize] = v,
                J::Pc(i, v) => st.pc[i as usize] = v,
                J::Pf(i, v) => st.pf[i as usize] = v,
                J::Pft(i, v) => st.pft[i as usize] = v,
                J::Pv(i, v) => st.pv[i as usize] = v,
                J::Parr(i, v) => st.parr[i as usize] = v,
                J::STime(v) => st.s_time = v,
                J::MAck(v) => st.m_ack = v,
                J::CSeq(v) => st.c_seq = v,
                J::Area(i, v) => st.area[i as usize] = v,
                J::Snap(i, v) => st.snaps[i as usize] = v,
                J::SnapMsg(v) => st.snap_msg = v,
            }
        }
    }
    fn slot_get(&self, r: SlotRef) -> Slot {
        let st = &self.st;
        match r {
            SlotRef::Ev(i) => st.ev[i],
            SlotRef::Pv(i) => st.pv[i],
            SlotRef::Parr(i) => st.parr[i],
            SlotRef::STime => st.s_time,
            SlotRef::MAck => st.m_ack,
            SlotRef::CSeq => st.c_seq,
            SlotRef::Area(i) => st.area[i],
        }
    }
    fn slot_set(&mut self, r: SlotRef, v: Slot) {
        let old = self.slot_get(r);
        let e = match r {
            SlotRef::Ev(i) => J::Ev(i as u32, old),
            SlotRef::Pv(i) => J::Pv(i as u32, old),
            SlotRef::Parr(i) => J::Parr(i as u32, old),
            SlotRef::STime => J::STime(old),
            SlotRef::MAck => J::MAck(old),
            SlotRef::CSeq => J::CSeq(old),
            SlotRef::Area(i) => J::Area(i as u32, old),
        };
        self.jsave(e);
        let st = &mut self.st;
        match r {
            SlotRef::Ev(i) => st.ev[i] = v,
            SlotRef::Pv(i) => st.pv[i] = v,
            SlotRef::Parr(i) => st.parr[i] = v,
            SlotRef::STime => st.s_time = v,
            SlotRef::MAck => st.m_ack = v,
            SlotRef::CSeq => st.c_seq = v,
            SlotRef::Area(i) => st.area[i] = v,
        }
    }
    fn set_snap(&mut self, i: usize, v: Snap) {
        self.jsave(J::Snap(i as u32, self.st.snaps[i]));
        self.st.snaps[i] = v;
    }
    fn set_snap_msg(&mut self, v: i64) {
        self.jsave(J::SnapMsg(self.st.snap_msg));
        self.st.snap_msg = v;
    }

    /* ---------------------------------------------------------------- value reads */

    #[inline]
    fn pend(&mut self, ctx: usize, n: u32, v: u32) {
        self.pend.push((ctx as u16, n as u8, v));
    }
    /// C: R(n, ctx), one MSG_ReadBits
    #[inline]
    fn r(&mut self, n: u32, ctx: usize) -> Res<u32> {
        if self.packing {
            let v = self.rd.read(n)?;
            self.pend(ctx, n, v);
            return Ok(v);
        }
        let v = self.s.get(ctx, n)?;
        self.wr.write(n, v);
        Ok(v)
    }
    /// C: Rpred(); the stream holds the zigzag difference from the prediction
    #[inline]
    fn rpred(&mut self, n: u32, ctx: usize, pred: u32) -> Res<u32> {
        let m = maskn(n);
        if self.packing {
            let v = self.rd.read(n)?;
            self.pend(ctx, n, zig(v.wrapping_sub(pred) & m, n));
            return Ok(v);
        }
        let v = unzig(self.s.get(ctx, n)?, n).wrapping_add(pred) & m;
        self.wr.write(n, v);
        Ok(v)
    }
    /// C: RF(); 32-bit float bits, difference taken in float order
    #[inline]
    fn rf(&mut self, ctx: usize, pred: u32) -> Res<u32> {
        if self.packing {
            let v = self.rd.read(32)?;
            self.pend(ctx, 32, zig(ford(v).wrapping_sub(ford(pred)), 32));
            return Ok(v);
        }
        let v = funord(unzig(self.s.get(ctx, 32)?, 32).wrapping_add(ford(pred)));
        self.wr.write(32, v);
        Ok(v)
    }
    /// C: Rp()
    #[inline]
    fn rp(&mut self, n: u32, ctx: usize, s: SlotRef) -> Res<u32> {
        let pred = self.slot_get(s).v;
        let v = self.rpred(n, ctx, pred)?;
        self.slot_set(s, Slot::set(v));
        Ok(v)
    }

    /* ---------------------------------------------------------------- message parser */

    fn read_string(&mut self, ctx: usize, limit: i32, big: bool) -> Res<()> {
        let mut n = 0i32;
        loop {
            if self.r(8, ctx)? == 0 {
                break;
            }
            n += 1;
            if if big { n >= limit - 1 } else { n > limit - 1 } {
                break;
            }
        }
        Ok(())
    }

    fn read_float(&mut self, fctx: usize, tctx: usize, fctx2: usize, t: FTgt, now_has: bool, now: u32) -> Res<u32> {
        let (slot, vslot, tslot) = match t {
            FTgt::Ent { num, i } => {
                let vi = ENT_EXTRAP[i];
                (
                    self.st.ef[num * EC + i],
                    if vi >= 0 { Some(self.st.ef[num * EC + vi as usize]) } else { None },
                    self.st.et[num * EC + i],
                )
            }
            FTgt::Ps { sl, name } => {
                let ext = PS_EXTRAP[name];
                (
                    self.st.pf[sl * PSN + name],
                    if ext >= 0 { Some(self.st.pf[sl * PSN + ext as usize]) } else { None },
                    self.st.pft[sl * PSN + name],
                )
            }
        };
        let v = if self.r(1, fctx)? == 0 {
            /* integral float */
            let tr = self.rpred(FLOAT_INT_BITS, tctx, trunc_pred(slot))?;
            fbits(((tr as i32) - 4096) as f32)
        } else {
            let (pred, nan) = float_pred(slot, vslot, tslot, now_has, now);
            /* NaN bit patterns from arithmetic differ between CPUs, so the packer never
            relies on one: the message is stored raw instead. Old files decode as before. */
            if nan && self.packing {
                bail!("non-finite prediction");
            }
            self.rf(fctx2, pred)?
        };
        match t {
            FTgt::Ent { num, i } => {
                let k = num * EC + i;
                self.jsave(J::Ef(k as u32, self.st.ef[k]));
                self.st.ef[k] = v;
                if now_has {
                    self.jsave(J::Et(k as u32, self.st.et[k]));
                    self.st.et[k] = Slot::set(now);
                }
            }
            FTgt::Ps { sl, name } => {
                let k = sl * PSN + name;
                self.jsave(J::Pf(k as u32, self.st.pf[k]));
                self.st.pf[k] = v;
                if now_has {
                    self.jsave(J::Pft(k as u32, self.st.pft[k]));
                    self.st.pft[k] = Slot::set(now);
                }
            }
        }
        Ok(v)
    }

    fn read_delta_entity(&mut self, num: usize) -> Res<()> {
        let cx = self.cx;
        if self.r(1, cx.e_rm)? != 0 {
            return Ok(());
        }
        if self.r(1, cx.e_nd)? == 0 {
            return Ok(());
        }
        let lc = self.r(8, cx.e_lc)? as usize;
        if lc > ENT_COUNT {
            bail!("entity lc");
        }
        for i in 0..lc {
            let bits = ENT_BITS[i];
            let k = num * EC + i;
            let ch = self.r(1, cx.e_c[i][self.st.ec[k] as usize])? as u8;
            self.jsave(J::Ec(k as u32, self.st.ec[k]));
            self.st.ec[k] = ch;
            if ch == 0 {
                continue;
            }
            if bits == 0 {
                if self.r(1, cx.e_z[i])? == 0 {
                    self.jsave(J::Ef(k as u32, self.st.ef[k]));
                    self.st.ef[k] = 0;
                    continue;
                }
                let now = self.st.ev[num * EC];
                self.read_float(cx.e_f[i], cx.e_t[i], cx.e_F[i], FTgt::Ent { num, i }, now.has != 0, now.v)?;
            } else if self.r(1, cx.e_z[i])? != 0 {
                self.rp(bits.unsigned_abs(), cx.e_v[i], SlotRef::Ev(k))?;
            }
        }
        Ok(())
    }

    /// returns the new m_iVehicleNum
    fn read_delta_ps(&mut self, vehicle: bool, from_veh: u32) -> Res<u32> {
        let cx = self.cx;
        let t = if vehicle {
            2
        } else if self.r(1, cx.p_pilot)? != 0 {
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
        let sl = if vehicle { 1 } else { 0 };
        let mut veh = from_veh;
        let lc = self.r(8, tg.lc)?;
        if lc as i32 > count as i32 {
            bail!("ps lc");
        }
        for i in 0..lc as usize {
            let name = name_a[i] as usize;
            let bits = bits_a[i];
            let k = sl * PSN + name;
            let ch = self.r(1, tg.c[i][self.st.pc[k] as usize])? as u8;
            self.jsave(J::Pc(k as u32, self.st.pc[k]));
            self.st.pc[k] = ch;
            if ch == 0 {
                continue;
            }
            let v = if bits == 0 {
                let now = self.st.pv[sl * PSN + PS_COMMANDTIME];
                self.read_float(tg.f[i], tg.t[i], tg.F[i], FTgt::Ps { sl, name }, now.has != 0, now.v)?
            } else {
                self.rp(bits.unsigned_abs(), tg.v[i], SlotRef::Pv(k))?
            };
            if name == PS_VEHICLENUM {
                veh = v;
            }
        }
        if self.r(1, tg.arr)? != 0 {
            const WIDTH: [u32; 4] = [16, 16, 16, 32];
            for g in 0..4 {
                if self.r(1, tg.grp[g])? == 0 {
                    continue;
                }
                let mask = self.r(16, tg.grpm[g])?;
                for i in 0..16 {
                    if mask >> i & 1 != 0 {
                        let w = if g == 0 && i == STAT_WEAPONS { MAX_WEAPONS } else { WIDTH[g] };
                        self.rp(w, tg.grpi[g][i], SlotRef::Parr(sl * 64 + g * 16 + i))?;
                    }
                }
            }
        }
        Ok(veh)
    }

    fn parse_snapshot(&mut self) -> Res<()> {
        let cx = self.cx;
        self.rp(32, cx.s_time, SlotRef::STime)?;
        let dn = self.r(8, cx.s_delta)?;
        self.r(8, cx.s_flags)?;
        let msgnum = self.st.seq;
        let mut delta: i64 = if dn == 0 { -1 } else { msgnum - dn as i64 };
        let mut valid = false;
        let mut old: Option<usize> = None;
        if delta <= 0 {
            valid = true;
        } else {
            let mut o = (delta & PACKET_MASK) as usize;
            if self.st.snaps[o].valid == 0 {
                while (delta & PACKET_MASK) != (msgnum & PACKET_MASK) && self.st.snaps[o].valid == 0 {
                    delta += 1;
                    o = (delta & PACKET_MASK) as usize;
                }
            }
            old = Some(o);
            if self.st.snaps[o].valid != 0 && self.st.snaps[o].message_num == delta {
                valid = true;
            }
        }
        let alen = self.r(8, cx.s_alen)?;
        /* the engine refuses an area mask over 32 bytes (cl_parse.cpp); store such a message raw */
        if self.packing && alen > 32 {
            bail!("area mask too long");
        }
        for i in 0..alen as usize {
            self.rp(8, cx.s_area, SlotRef::Area(i))?;
        }
        let from = match old {
            Some(o) => self.st.snaps[o].vehnum,
            None => 0,
        };
        let veh = self.read_delta_ps(false, from)?;
        if veh != 0 {
            self.read_delta_ps(true, 0)?;
        }
        let mut prev = 0u32;
        loop {
            let num = self.rpred(GENTITYNUM_BITS, cx.s_num, prev)?;
            if num as usize == MAX_GENTITIES - 1 {
                break;
            }
            prev = num;
            self.read_delta_entity(num as usize)?;
        }
        if valid {
            let mut o = self.st.snap_msg + 1;
            if msgnum - o >= PACKET_MASK + 1 {
                o = msgnum - PACKET_MASK;
            }
            while o < msgnum {
                let k = (o & PACKET_MASK) as usize;
                if self.st.snaps[k].valid != 0 {
                    let mut s = self.st.snaps[k];
                    s.valid = 0;
                    self.set_snap(k, s);
                }
                o += 1;
            }
            self.set_snap((msgnum & PACKET_MASK) as usize, Snap { valid: 1, message_num: msgnum, vehnum: veh });
            self.set_snap_msg(msgnum);
        }
        Ok(())
    }

    fn parse_gamestate(&mut self) -> Res<()> {
        let cx = self.cx;
        for i in 0..=PACKET_MASK as usize {
            self.set_snap(i, Snap::default());
        }
        self.set_snap_msg(0);
        self.rp(32, cx.g_cseq, SlotRef::CSeq)?;
        let mut prev = 0xFFFF_FFFFu32;
        loop {
            let cmd = self.r(8, cx.g_cmd)?;
            if cmd == SVC_EOF {
                break;
            }
            if cmd == SVC_CONFIGSTRING {
                prev = self.rpred(16, cx.g_csi, prev.wrapping_add(1) & 0xFFFF)?;
                /* the engine refuses an index from MAX_CONFIGSTRINGS on; store such a message raw */
                if self.packing && prev >= MAX_CONFIGSTRINGS {
                    bail!("configstring index out of range");
                }
                self.read_string(cx.g_cs, 8192, true)?;
            } else if cmd == SVC_BASELINE {
                let num = self.r(GENTITYNUM_BITS, cx.g_bnum)?;
                self.read_delta_entity(num as usize)?;
            } else {
                bail!("bad gamestate command");
            }
        }
        self.r(32, cx.g_client)?;
        self.r(32, cx.g_feed)?;
        self.r(16, cx.g_rmg)?;
        Ok(())
    }

    fn parse_message(&mut self) -> Res<()> {
        let cx = self.cx;
        self.rp(32, cx.m_ack, SlotRef::MAck)?;
        loop {
            let cmd = self.r(8, cx.m_cmd)?;
            if cmd == SVC_EOF {
                return Ok(());
            }
            match cmd {
                SVC_NOP | SVC_MAPCHANGE => {}
                SVC_SERVERCOMMAND => {
                    self.rp(32, cx.c_seq, SlotRef::CSeq)?;
                    self.read_string(cx.c_str, 1024, false)?;
                }
                SVC_SNAPSHOT => self.parse_snapshot()?,
                SVC_GAMESTATE => self.parse_gamestate()?,
                SVC_SETGAME => {
                    for _ in 0..64 {
                        if self.r(8, cx.m_game)? == 0 {
                            break;
                        }
                    }
                }
                _ => bail!("unsupported command"),
            }
        }
    }
}

fn trunc_pred(bits: u32) -> u32 {
    let x = f32b(bits) as f64;
    if x == x && x.abs() < 4096.0 && x == (x as i64) as f64 {
        return ((x as i64) + 4096) as u32;
    }
    4096
}

/// The prediction, and whether the arithmetic produced a NaN (its bits are then whatever this
/// CPU makes, so the packer must not use it).
fn float_pred(base: u32, vslot: Option<u32>, tslot: Slot, now_has: bool, now: u32) -> (u32, bool) {
    let vs = match vslot {
        Some(v) if now_has => v,
        _ => return (base, false),
    };
    let vel = f32b(vs);
    let dt: i64 = now as i64 - (if tslot.has != 0 { tslot.v } else { now }) as i64;
    if vel == 0.0 || dt == 0 || vel != vel || dt < 0 || dt > 1000 {
        return (base, false);
    }
    let x: f64 = f32b(base) as f64 + vel as f64 * dt as f64 / 1000.0;
    let y = x as f32;
    if y.is_infinite() && !x.is_infinite() {
        return (base, false);
    }
    (fbits(y), x.is_nan())
}

/* ------------------------------------------------------------------ pack / unpack streams */

pub fn pack_streams(data: &[u8], st: &mut Stats) -> Streams {
    let cx = cx();
    let pad = padded(data);
    let mut p = P1 {
        cx,
        packing: true,
        rd: BReader::empty(),
        pend: Vec::new(),
        s: Streams::new(),
        wr: BWriter::default(),
        st: Box::new(St::new()),
        journal: false,
        j: Vec::new(),
    };
    *st = Stats::default();
    let size = data.len();
    let mut pos = 0usize;
    let mut prev_seq: i32 = 0;
    while pos + 8 <= size {
        let seq = rd32(&data[pos..]) as i32;
        let ln = rd32(&data[pos + 4..]) as i32;
        if ln < 0 || pos + 8 + ln as usize > size {
            break;
        }
        let ln = ln as usize;
        p.s.put(cx.M_SEQ, 32, (seq as i64 - prev_seq as i64 - 1) as u32);
        prev_seq = seq;
        p.st.seq = seq as i64;
        p.rd = BReader { d: &pad[pos + 8..], n: ln * 8, pos: 0 };
        p.pend.clear();
        p.j.clear();
        p.journal = true;
        if p.parse_message().is_err() {
            p.rollback();
            p.journal = false;
            p.s.put(cx.M_KIND, 8, 1);
            p.s.put(cx.M_RAWLEN, 32, ln as u32);
            p.s.s[cx.M_RAW * PLANES].extend_from_slice(&data[pos + 8..pos + 8 + ln]);
            p.s.present[cx.M_RAW * PLANES] = true;
            st.raw += 1;
            pos += 8 + ln;
            continue;
        }
        p.journal = false;
        p.s.put(cx.M_KIND, 8, 0);
        let pend = std::mem::take(&mut p.pend);
        for &(c, n, v) in &pend {
            p.s.put(c as usize, n as u32, v);
        }
        p.pend = pend;
        let mut tail = p.rd.n - p.rd.pos;
        st.parsed += 1;
        st.tail_bytes += (tail / 8) as i64;
        p.s.put(cx.M_TAILN, 32, tail as u32);
        while tail > 0 {
            let k = if tail < 24 { tail as u32 } else { 24 };
            let v = p.rd.raw(k).expect("tail within message");
            p.s.put(cx.M_TAIL, k, v);
            tail -= k as usize;
        }
        pos += 8 + ln;
    }
    p.s.put(cx.M_KIND, 8, 2);
    p.s.s[cx.M_TRAILER * PLANES].extend_from_slice(&data[pos..]);
    p.s.present[cx.M_TRAILER * PLANES] = true;
    p.s
}

/// Damaged-file checks beyond C: kind > 2 is corrupt, and the output may never
/// grow past the size recorded in the header. A valid file decodes exactly as in C.
fn unpack_body(p: &mut P1, out: &mut Sink, size: u64) -> Res<()> {
    let cx = p.cx;
    let mut prev_seq: i32 = 0;
    let room = |out: &Sink| size.saturating_sub(out.len());
    loop {
        let kind = p.s.get(cx.M_KIND, 8)?;
        if kind == 2 {
            break;
        }
        if kind > 1 {
            bail!("bad message kind");
        }
        if room(out) < 8 {
            bail!("output larger than recorded size");
        }
        let seq = (prev_seq as u32).wrapping_add(1).wrapping_add(p.s.get(cx.M_SEQ, 32)?) as i32;
        prev_seq = seq;
        p.st.seq = seq as i64;
        if kind == 1 {
            let n = p.s.get(cx.M_RAWLEN, 32)? as usize;
            let k = cx.M_RAW * PLANES;
            let c = p.s.cur[k];
            if n > p.s.s[k].len() - c {
                bail!("raw stream exhausted");
            }
            if n as u64 > room(out) - 8 {
                bail!("output larger than recorded size");
            }
            out.put_u32(seq as u32)?;
            out.put_u32(n as u32)?;
            out.put(&p.s.s[k][c..c + n])?;
            p.s.cur[k] += n;
            continue;
        }
        p.wr.reset();
        p.parse_message()?;
        if (p.wr.out.len() as u64) > room(out) - 8 {
            bail!("output larger than recorded size");
        }
        let mut tail = p.s.get(cx.M_TAILN, 32)?;
        if tail as u64 > (room(out) - 8 - p.wr.out.len() as u64).saturating_mul(8).saturating_add(7) {
            bail!("bad tail");
        }
        while tail > 0 {
            let k = if tail < 24 { tail } else { 24 };
            let v = p.s.get(cx.M_TAIL, k)?;
            p.wr.raw(v, k);
            tail -= k;
        }
        if p.wr.nacc != 0 {
            bail!("unaligned message end");
        }
        out.put_u32(seq as u32)?;
        out.put_u32(p.wr.out.len() as u32)?;
        out.put(&p.wr.out)?;
    }
    /* strict: every stream used up exactly (the trailer is the rest of its stream) */
    let tk = cx.M_TRAILER * PLANES;
    for k in 0..p.s.s.len() {
        if k != tk && p.s.cur[k] != p.s.s[k].len() {
            bail!("data left over after the end");
        }
    }
    let t = &p.s.s[tk];
    if t.len() as u64 > room(out) {
        bail!("output larger than recorded size");
    }
    out.put(t)?;
    Ok(())
}

/// C: unpack_streams(); Err carries fail_why
pub fn unpack_streams(s: Streams, out: &mut Sink, size: u64) -> Res<()> {
    let mut p = P1 {
        cx: cx(),
        packing: false,
        rd: BReader::empty(),
        pend: Vec::new(),
        s,
        wr: BWriter::default(),
        st: Box::new(St::new()),
        journal: false,
        j: Vec::new(),
    };
    unpack_body(&mut p, out, size)
}

/* ------------------------------------------------------------------ container mode 0 */

fn stream_name(ctx: usize, plane: usize) -> String {
    let mut s = if plane != 0 { format!("{}#{}", cx().names[ctx], plane) } else { cx().names[ctx].clone() };
    s.truncate(71); /* snprintf(dst, 72, ...) */
    s
}

/// False if LZMA encoding failed (the caller falls back).
pub fn encode_container(out: &mut Vec<u8>, s: &Streams, orig: &[u8], fast: bool) -> bool {
    let cx = cx();
    let mut list: Vec<(String, usize)> = Vec::new();
    for c in 0..cx.names.len() {
        for b in 0..PLANES {
            if s.present[c * PLANES + b] {
                list.push((stream_name(c, b), c * PLANES + b));
            }
        }
    }
    /* qsort by strcmp; names are unique */
    list.sort_by(|a, b| a.0.as_bytes().cmp(b.0.as_bytes()));
    let mut toc = Vec::new();
    let mut body = Vec::new();
    for (name, k) in &list {
        toc.push(name.len() as u8);
        toc.extend_from_slice(name.as_bytes());
        put_u32(&mut toc, s.s[*k].len() as u32);
        body.extend_from_slice(&s.s[*k]);
    }
    let mut tocc = Vec::new();
    if !lz_encode(&mut tocc, &toc, 3, 2, fast) {
        return false;
    }
    let h = sha256(orig);
    out.extend_from_slice(&MAGIC);
    out.push(0);
    put_u64(out, orig.len() as u64);
    out.extend_from_slice(&h);
    out.extend_from_slice(&cx.model_fp);
    put_u32(out, tocc.len() as u32);
    put_u32(out, list.len() as u32);
    out.extend_from_slice(&tocc);
    lz_encode(out, &body, 0, 0, fast)
}

/// C: find_stream(). Strict: a name holding a NUL byte is refused (C stopped at it), and a
/// plane suffix must be exactly one digit 1..3 (C's atoi() also accepted "#1junk", "# 2").
fn find_stream(name: &[u8]) -> Option<usize> {
    if name.contains(&0) {
        return None;
    }
    let (base, plane) = match name.iter().position(|&b| b == b'#') {
        Some(h) => {
            let suf = &name[h + 1..];
            if suf.len() != 1 || suf[0] < b'1' || suf[0] >= b'0' + PLANES as u8 {
                return None;
            }
            (&name[..h], (suf[0] - b'0') as usize)
        }
        None => (name, 0),
    };
    let c = cx().names.iter().position(|n| n.as_bytes() == base)?;
    Some(c * PLANES + plane)
}

/// Mode 0 body (after the common header). Err carries the reason.
/// Damaged-file checks beyond C:
/// - the TOC is read and checked in full first (known names, no duplicates, no trailing
///   bytes), and its lengths must sum to at most 8 x size + 64 MiB (a 1-bit read takes one
///   body byte);
/// - the body is then decoded straight into each stream at its declared length, so memory
///   never exceeds what the TOC declares, and it must end exactly there;
/// - both LZMA streams must be complete and use all their input;
/// - after the end message, every stream must be used up.
pub fn decode_mode0(blob: &[u8], size: u64, out: &mut Sink) -> Result<(), &'static str> {
    let len = blob.len();
    let mut pos = 45;
    if len - pos < 16 {
        return Err("truncated");
    }
    if blob[pos..pos + 8] != cx().model_fp {
        return Err("packed with a different model version");
    }
    pos += 8;
    let tl = rd32(&blob[pos..]) as usize;
    let count = rd32(&blob[pos + 4..]);
    pos += 8;
    if tl > len - pos || count as usize > MAX_CTX * PLANES {
        return Err("truncated");
    }
    let max_toc = MAX_CTX * PLANES * 80;
    let max_body = size.saturating_mul(8).saturating_add(64 << 20);
    let mut toc = Vec::new();
    if !lz_decode(&mut toc, &blob[pos..pos + tl], max_toc) {
        return Err("corrupt data");
    }
    let mut s = Streams::new();
    let mut order: Vec<(usize, usize)> = Vec::with_capacity(count as usize);
    let mut t = 0usize;
    let mut total = 0u64;
    for _ in 0..count {
        if t >= toc.len() {
            return Err("stream table does not match the body");
        }
        let nl = toc[t] as usize;
        if nl >= 72 || 5 + nl > toc.len() - t {
            return Err("stream table does not match the body");
        }
        let name = &toc[t + 1..t + 1 + nl];
        let ln = rd32(&toc[t + 1 + nl..]) as usize;
        t += 5 + nl;
        let k = match find_stream(name) {
            Some(k) if !s.present[k] => k,
            _ => return Err("stream table does not match the body"),
        };
        s.present[k] = true;
        total += ln as u64;
        order.push((k, ln));
    }
    if t != toc.len() {
        return Err("stream table does not match the body");
    }
    if total > max_body {
        return Err("stream table larger than the recorded size allows");
    }
    drop(toc);
    let mut lz = match LzDec::new(&blob[pos + tl..]) {
        Some(d) => d,
        None => return Err("corrupt data"),
    };
    for &(k, ln) in &order {
        if !lz.read(&mut s.s[k], ln) {
            return Err("stream table does not match the body");
        }
    }
    if !lz.finish() {
        return Err("stream table does not match the body");
    }
    drop(lz);
    unpack_streams(s, out, size).map_err(|f| f.0)
}
