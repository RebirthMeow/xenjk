/*
 * DMZ format v2 (mode 2 containers), included by dmpack.c after the v1 code.
 *
 * v1 stores each parsed value as a byte plane and LZMA-compresses the planes. v2
 * codes every value with an adaptive binary arithmetic coder (hashed context
 * models mixed by an lpaq-style logistic mixer) and adds physics predictors for
 * players, found while measuring:
 *   - velocity from simplified pmove (friction, accelerate, gravity) over the
 *     trajectory clock, picking whichever of five hypotheses matched last time;
 *   - position along that simulated path, corrected to the decoded new velocity;
 *   - copies: a spectator's ps origin equals the followed player's position, and
 *     some invisible entities carry the ps origin or a player's position;
 *   - angles on the 1/65536-turn grid coded as step counts.
 *
 * Coding order. Only flags and integers steer the parse, never a full-precision
 * float. So each message is decoded in two passes:
 *   phase 1: walk the message in parse order, coding flags, integers, text bytes,
 *            integral floats and grid angles as they are read;
 *   phase 2: code the remaining (deferred) full floats per entity: players first
 *            (vz, horizontal velocity, then position, so position can use the new
 *            velocity), then the playerstate (origin copied from the followed
 *            player), then all other entities (copies of the playerstate/players).
 * The decoder then writes the message bits in parse order. The encoder parses
 * first (collecting raw values) and replays exactly the decoder's order.
 *
 * All model arithmetic is integer or IEEE double without fused multiply-add, and
 * sin/cos are our own, so a file decodes identically on any machine.
 */

#define MODEL2_VERSION 3

/* ------------------------------------------------------------------ deterministic trig */

static double d_sin_poly(double x) { /* |x| <= pi/2 */
    double x2 = x * x;
    double t = x, s = x;
    for (int k = 1; k <= 9; k++) {
        t = -t * x2 / ((2.0 * k) * (2.0 * k + 1.0));
        s += t;
    }
    return s;
}
static double d_sin(double x) {
    const double PI = 3.14159265358979323846, TWO_PI = 6.28318530717958647692;
    if (x != x || x > 1e9 || x < -1e9) return 0;
    double r = x - floor(x / TWO_PI + 0.5) * TWO_PI; /* about [-pi, pi] */
    if (r > PI / 2) r = PI - r;
    else if (r < -PI / 2) r = -PI - r;
    return d_sin_poly(r);
}
static double d_cos(double x) { return d_sin(x + 1.57079632679489661923); }

/* ------------------------------------------------------------------ binary arithmetic coder */

typedef struct {
    buf_t out;
    const uint8_t *in;
    size_t inlen, inpos;
    uint32_t x1, x2, x;
    int dec;
} acs_t;
static acs_t AC;

static inline uint8_t ac_next(void) { return AC.inpos < AC.inlen ? AC.in[AC.inpos++] : 0; }

static void ac_start_enc(void) {
    AC.out.n = 0;
    AC.dec = 0;
    AC.x1 = 0;
    AC.x2 = 0xffffffffu;
}
static void ac_start_dec(const uint8_t *p, size_t n) {
    AC.dec = 1;
    AC.in = p;
    AC.inlen = n;
    AC.inpos = 0;
    AC.x1 = 0;
    AC.x2 = 0xffffffffu;
    AC.x = 0;
    for (int i = 0; i < 4; i++) AC.x = (AC.x << 8) | ac_next();
}
static void ac_flush(void) {
    for (int i = 0; i < 4; i++) {
        buf_byte(&AC.out, (uint8_t)(AC.x1 >> 24));
        AC.x1 <<= 8;
    }
}
/* p16 = P(bit == 1). Encoder: codes bit. Decoder: returns the decoded bit. */
static inline int ac_bit(int bit, uint32_t p16) {
    uint32_t xmid = AC.x1 + (uint32_t)(((uint64_t)(AC.x2 - AC.x1) * p16) >> 16);
    if (AC.dec) bit = AC.x <= xmid;
    if (bit) AC.x2 = xmid;
    else AC.x1 = xmid + 1;
    while (((AC.x1 ^ AC.x2) & 0xff000000u) == 0) {
        if (!AC.dec) buf_byte(&AC.out, (uint8_t)(AC.x2 >> 24));
        AC.x1 <<= 8;
        AC.x2 = (AC.x2 << 8) | 255;
        if (AC.dec) AC.x = (AC.x << 8) | ac_next();
    }
    return bit;
}

/* ------------------------------------------------------------------ context models and mixer */

#define TBITS 24
#define AUXN 1027
#define NIN 4
static uint32_t *MT;      /* hashed probability states: p16 | count << 16 */
static int32_t *MW;       /* mixer weights [MAX_CTX * 4 roles][NIN] */
static uint8_t *LK;       /* last bit-length (or bit) per (ctx, aux) */
static uint32_t *LV;      /* last value per (ctx, aux) */
static uint8_t *LE;       /* last "equal" flags per (ctx, aux) */
static uint8_t HIST[MAX_CTX], GK[MAX_CTX], IS_EA[MAX_CTX];
static uint32_t RTAB[256];
static short STRETCH[4096];
#define RLIMIT 255
#define MIXLR 1

static int squash(int d) {
    static const int t[33] = {1, 2, 3, 6, 10, 16, 27, 45, 73, 120, 194, 310, 488, 747, 1101, 1546, 2047,
                              2549, 2994, 3348, 3607, 3785, 3901, 3975, 4024, 4050, 4068, 4079, 4085, 4089, 4092, 4093, 4094};
    if (d > 2047) return 4095;
    if (d < -2047) return 1;
    int w = d & 127;
    d = (d >> 7) + 16;
    return (t[d] * (128 - w) + t[d + 1] * w + 64) >> 7;
}

static inline uint32_t hash4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= (d + 0x27D4EB2Fu) * 0x27D4EB2Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 13;
    return h & ((1u << TBITS) - 1);
}

static inline int auxi(int aux) { return aux < 0 || aux >= 1026 ? 1026 : aux; }

static void model_reset(void) {
    if (!MT) {
        MT = xmalloc(sizeof(uint32_t) << TBITS);
        MW = xmalloc(sizeof(int32_t) * MAX_CTX * 4 * NIN);
        LK = xmalloc((size_t)MAX_CTX * AUXN);
        LV = xmalloc((size_t)MAX_CTX * AUXN * 4);
        LE = xmalloc((size_t)MAX_CTX * AUXN);
        for (int i = 0; i < 256; i++) RTAB[i] = (uint32_t)(65536 * 2 / (2 * i + 3));
        int pi = 0;
        for (int x = -2047; x <= 2047; x++) {
            int v = squash(x);
            for (int j = pi; j <= v; j++) STRETCH[j] = (short)x;
            pi = v + 1;
        }
        for (int j = pi; j < 4096; j++) STRETCH[j] = 2047;
        for (int c = 0; c < nctx; c++) /* entity angle-step contexts: "e.A<i>" */
            IS_EA[c] = ctx_name[c][0] == 'e' && ctx_name[c][1] == '.' && ctx_name[c][2] == 'A' &&
                       ctx_name[c][3] >= '0' && ctx_name[c][3] <= '9';
    }
    for (size_t i = 0; i < (1u << TBITS); i++) MT[i] = 32768;
    for (size_t i = 0; i < (size_t)MAX_CTX * 4 * NIN; i++) MW[i] = (i % NIN) == NIN - 1 ? 0 : 22000;
    memset(LK, 255, (size_t)MAX_CTX * AUXN);
    memset(LV, 0, (size_t)MAX_CTX * AUXN * 4);
    memset(LE, 0, (size_t)MAX_CTX * AUXN);
    memset(HIST, 0, sizeof HIST);
    memset(GK, 0, sizeof GK);
}

/* one binary decision from ns hashed models, mixed; returns the (de)coded bit */
static int cmix(int bit, const uint32_t *slots, int ns, int ctx, int role) {
    int st[NIN];
    int32_t *w = &MW[((size_t)ctx * 4 + role) * NIN];
    int64_t dot = 0;
    for (int i = 0; i < ns; i++) {
        st[i] = STRETCH[(MT[slots[i]] & 0xFFFF) >> 4];
        dot += (int64_t)w[i] * st[i];
    }
    st[ns] = 256;
    dot += (int64_t)w[ns] * 256;
    int pr = squash((int)(dot >> 16));
    uint32_t p16 = (uint32_t)pr << 4;
    if (p16 < 32) p16 = 32;
    if (p16 > 65503) p16 = 65503;
    bit = ac_bit(bit, p16);
    int err = ((bit << 12) - pr) * MIXLR;
    for (int i = 0; i <= ns; i++) w[i] += (st[i] * err) >> 10;
    for (int i = 0; i < ns; i++) {
        uint32_t s = MT[slots[i]];
        uint32_t p = s & 0xFFFF, n = s >> 16;
        int target = bit ? 65535 : 0;
        p = (uint32_t)((int)p + (int)(((int64_t)(target - (int)p) * RTAB[n]) >> 16));
        if ((int)n < RLIMIT) n++;
        MT[slots[i]] = p | n << 16;
    }
    return bit;
}

/* Code an n-bit value (already a zigzag residual where predicted). aux: entity
   number, 1024 + playerstate slot, or -1. Returns the value (decoded when decoding). */
static uint32_t acval(int ctx, int n, uint32_t v, int aux, int hint) {
    int dec = AC.dec;
    size_t ai = (size_t)ctx * AUXN + auxi(aux);
    uint8_t *lk = &LK[ai];
    uint32_t sl[3];
    if (n == 1) {
        sl[0] = hash4(ctx, 1, *lk, HIST[ctx] & 3);
        sl[1] = hash4(ctx, 2, HIST[ctx] & 63, 0);
        sl[2] = hash4(ctx, 3, *lk, 0);
        v = (uint32_t)cmix((int)(v & 1), sl, 3, ctx, 0);
        *lk = (uint8_t)v;
        HIST[ctx] = (uint8_t)(HIST[ctx] << 1 | v);
        return v;
    }
    if (n == 16 && IS_EA[ctx] && aux >= 0) {
        /* entity angle steps: sign and magnitude, per-entity contexts */
        uint32_t m = 0;
        int sg = 0, k = 0;
        if (!dec) {
            int32_t x = (v & 1) ? -(int32_t)((v + 1) >> 1) : (int32_t)(v >> 1);
            m = x < 0 ? (uint32_t)-x : (uint32_t)x;
            sg = x < 0;
            while (k < 32 && (m >> k)) k++;
        }
        int node = 1;
        for (int b = 4; b >= 0; b--) {
            sl[0] = hash4(ctx, 5000 + node, *lk, aux);
            sl[1] = hash4(ctx, 5100 + node, *lk, LE[ai]);
            sl[2] = hash4(ctx, 5200 + node, aux, 0);
            int bit = cmix((k >> b) & 1, sl, 3, ctx, 2);
            node = node * 2 + bit;
        }
        k = node - 32;
        if (k > 16) fail("bad angle step");
        if (k) {
            sl[0] = hash4(ctx, 5300, aux, LE[ai] & 1);
            sl[1] = hash4(ctx, 5301, k, LE[ai] & 1);
            sl[2] = hash4(ctx, 5302, aux, k);
            sg = cmix(sg, sl, 3, ctx, 0);
        } else {
            sg = 0;
        }
        uint32_t prefix = 1, mm = k ? 1u << (k - 1) : 0;
        for (int i = k - 2; i >= 0; i--) {
            sl[0] = hash4(ctx, 6000 + k, prefix, aux);
            sl[1] = hash4(ctx, 7000 + k, prefix, 0);
            sl[2] = hash4(ctx, 8000 + k * 40 + i, aux, sg);
            int bit = cmix((m >> i) & 1, sl, 3, ctx, 3);
            if (bit) mm |= 1u << i;
            prefix = prefix * 2 + bit;
        }
        *lk = (uint8_t)k;
        LE[ai] = (uint8_t)sg;
        int32_t x = sg ? -(int32_t)mm : (int32_t)mm;
        return x < 0 ? (uint32_t)(-2 * x - 1) & 0xFFFF : (uint32_t)(2 * x) & 0xFFFF;
    }
    if (*lk != 255) {
        /* same value as last time in this slot? */
        sl[0] = hash4(ctx, 100, LE[ai], 0);
        sl[1] = hash4(ctx, 101, HIST[ctx] & 15, 0);
        sl[2] = hash4(ctx, 102, *lk, 0);
        int eq = cmix(!dec && v == LV[ai], sl, 3, ctx, 1);
        LE[ai] = (uint8_t)((LE[ai] << 1 | eq) & 3);
        HIST[ctx] = (uint8_t)(HIST[ctx] << 1 | eq);
        if (eq) return LV[ai];
    }
    int k = 0;
    if (!dec)
        while (k < 32 && (v >> k)) k++;
    int node = 1;
    for (int b = 5; b >= 0; b--) {
        sl[0] = hash4(ctx, 2 + node, *lk, (uint32_t)n | (uint32_t)hint << 8);
        sl[1] = hash4(ctx, 70 + node, GK[ctx], (uint32_t)hint);
        sl[2] = hash4(ctx, 140 + node, 0, (uint32_t)n);
        int bit = cmix((k >> b) & 1, sl, 3, ctx, 2);
        node = node * 2 + bit;
    }
    k = node - 64;
    if (k > n) fail("bad value length");
    uint32_t prefix = 1, val = k ? 1u << (k - 1) : 0;
    for (int i = k - 2; i >= 0; i--) {
        int depth = k - 2 - i;
        sl[0] = hash4(ctx, 200 + k * 40 + i, depth < 3 ? prefix : 0, depth < 3 ? *lk : 255);
        sl[1] = hash4(ctx, 2000 + i, 0, 0);
        sl[2] = hash4(ctx, 3000 + k * 40 + i, depth < 6 ? prefix : 0, 0);
        int bit = cmix((v >> i) & 1, sl, 3, ctx, 3);
        if (bit) val |= 1u << i;
        prefix = prefix * 2 + bit;
    }
    LV[ai] = val;
    *lk = (uint8_t)k;
    GK[ctx] = (uint8_t)k;
    return val;
}

/* predicted n-bit value: codes the zigzag residual; returns the value */
static uint32_t acpred(int ctx, int n, uint32_t v, uint32_t pred, int aux, int hint) {
    uint32_t m = maskn(n);
    uint32_t z = AC.dec ? 0 : zig((v - pred) & m, n);
    z = acval(ctx, n, z, aux, hint);
    return AC.dec ? (unzig(z, n) + pred) & m : v;
}
/* 32-bit float bits, residual in float order */
static uint32_t acfloat(int ctx, uint32_t v, uint32_t pred, int aux, int hint) {
    uint32_t z = AC.dec ? 0 : zig(ford(v) - ford(pred), 32);
    z = acval(ctx, 32, z, aux, hint);
    return AC.dec ? funord(unzig(z, 32) + ford(pred)) : v;
}

/* ------------------------------------------------------------------ model state */

enum { I_T = 0, I_PY = 1, I_PX = 2, I_YAW = 3, I_PZ = 4, I_PITCH = 5, I_VX = 6, I_VY = 7, I_ETYPE = 8, I_VZ = 10,
       I_GND = 22, I_SPEED = 31, I_MD = 51, I_O2Z = 53, I_O2X = 56, I_O2Y = 60 };
#define PS_VIEWHEIGHT_NAME 22
#define NSTEP 3
static const double STEPS[NSTEP] = {3.5, 4.0, 8.2};
#define NHYP 5 /* keys-ground, keys-air, nokeys-ground, coast, base (v + a dt) */

typedef struct {
    double ema[NSTEP];
    int besth[3];
    int clamp[3];
    double pvx, pvy, pvz;
    int64_t pvt;
    int pv_has;
} phent_t;

typedef struct {
    uint32_t ef[MAX_GENTITIES][ENT_COUNT];  /* entity float bits */
    slot_t ev[MAX_GENTITIES][ENT_COUNT];    /* entity integer values */
    slot_t et[MAX_GENTITIES][ENT_COUNT];    /* trajectory time each float was last set */
    uint32_t efp[MAX_GENTITIES][ENT_COUNT]; /* the float's value before that, and its time */
    slot_t etp[MAX_GENTITIES][ENT_COUNT];
    uint8_t ec[MAX_GENTITIES][ENT_COUNT];   /* changed flag last time */
    slot_t ev0t[MAX_GENTITIES];             /* server time when pos.trTime was last set */
    uint8_t pc[2][PS_NAME_COUNT];
    uint32_t pf[2][PS_NAME_COUNT], pfp[2][PS_NAME_COUNT];
    slot_t pft[2][PS_NAME_COUNT], pftp[2][PS_NAME_COUNT], pv[2][PS_NAME_COUNT];
    slot_t parr[2][4][16];
    slot_t s_time, m_ack, c_seq, area[256];
    /* physics */
    phent_t phe[MAX_GENTITIES];
    double ph_g;
    uint8_t psmatch[MAX_GENTITIES];
    int16_t o2k[MAX_GENTITIES];
    float o2off[MAX_GENTITIES];
    int follow;
    int snap_end;
} m2_t;
static m2_t *M;

/* parse state (kept apart from the model so a failed parse can be rolled back) */
typedef struct {
    snap_t snaps[PACKET_MASK + 1];
    int64_t snap_msg;
    int64_t seq;
} p2_t;
static p2_t *P2;

static int e_G[ENT_COUNT], e_A[ENT_COUNT], TG[3][MAXPS], TA[3][MAXPS];
static int ph_c[8][3], ph_cc[3], ph_ci[6], ph_cp[3];
static int ENT_ISVEL[ENT_COUNT], PS_ISVEL[PS_NAME_COUNT], ENT_POSOF[ENT_COUNT], PS_POSOF[PS_NAME_COUNT];

static void init_v2_contexts(void) {
    static const char tags[3] = {'p', 'q', 'v'};
    const int counts[3] = {PLAYER_COUNT, PILOT_COUNT, VEHICLE_COUNT};
    for (int i = 0; i < ENT_COUNT; i++) {
        e_G[i] = intern("e.G%d", i);
        e_A[i] = intern("e.A%d", i);
    }
    for (int t = 0; t < 3; t++)
        for (int i = 0; i < counts[t]; i++) {
            TG[t][i] = intern("%c.G%d", tags[t], i);
            TA[t][i] = intern("%c.A%d", tags[t], i);
        }
    static const char *cn[8] = {"v1", "v2", "vx", "vy", "vz", "px", "py", "pz"};
    for (int a = 0; a < 8; a++)
        for (int r = 0; r < 3; r++) ph_c[a][r] = intern("e.F%s.%c", cn[a], "gat"[r]);
    for (int r = 0; r < 3; r++) ph_cc[r] = intern("e.Fvc.%c", "gat"[r]);
    static const char *ci[6] = {"e.Fi.x", "e.Fi.y", "e.Fi.z", "e.Fo2.x", "e.Fo2.y", "e.Fo2.z"};
    for (int a = 0; a < 6; a++) ph_ci[a] = intern(ci[a]);
    ph_cp[0] = intern("p.Ffol.x");
    ph_cp[1] = intern("p.Ffol.y");
    ph_cp[2] = intern("p.Ffol.z");
    for (int i = 0; i < ENT_COUNT; i++) ENT_POSOF[i] = -1;
    for (int i = 0; i < PS_NAME_COUNT; i++) PS_POSOF[i] = -1;
    for (int i = 0; i < ENT_COUNT; i++)
        if (ENT_EXTRAP[i] >= 0) { ENT_ISVEL[ENT_EXTRAP[i]] = 1; ENT_POSOF[ENT_EXTRAP[i]] = i; }
    for (int i = 0; i < PS_NAME_COUNT; i++)
        if (PS_EXTRAP[i] >= 0) { PS_ISVEL[PS_EXTRAP[i]] = 1; PS_POSOF[PS_EXTRAP[i]] = i; }
}

/* ------------------------------------------------------------------ float helpers */

typedef struct { uint32_t *v; slot_t *t; uint32_t *pv; slot_t *pt; } fl_t;

static fl_t ent_fl(int num, int i) { return (fl_t){&M->ef[num][i], &M->et[num][i], &M->efp[num][i], &M->etp[num][i]}; }
static fl_t ps_fl(int sl, int name) { return (fl_t){&M->pf[sl][name], &M->pft[sl][name], &M->pfp[sl][name], &M->pftp[sl][name]}; }

static int bitlen32(uint32_t x) { int k = 0; while (k < 32 && (x >> k)) k++; return k; }
static inline uint32_t orddist(uint32_t a, uint32_t b) { uint32_t x = ford(a), y = ford(b); return x > y ? x - y : y - x; }

static uint32_t to_f32(double x, uint32_t fallback) {
    if (x != x) return fallback;
    float y = (float)x;
    if (isinf(y) && !isinf(x)) return fallback;
    return fbits(y);
}

static double accel2(const fl_t *f) {
    if (!f->t->has || !f->pt->has) return 0;
    int64_t d = (int64_t)f->t->v - (int64_t)f->pt->v;
    if (d <= 0 || d > 1000) return 0;
    double a = ((double)f32(*f->v) - (double)f32(*f->pv)) / ((double)d / 1000.0);
    return a == a && fabs(a) < 1e7 ? a : 0;
}

/* position: base + (v + a dt / 2) dt; velocity: v + a dt; anything else: last value */
static uint32_t float_pred2(const fl_t *self, const fl_t *vel, int is_vel, int now_has, uint32_t now) {
    uint32_t base = *self->v;
    if (!now_has || !self->t->has) return base;
    int64_t d = (int64_t)now - (int64_t)self->t->v;
    if (d <= 0 || d > 1000) return base;
    double dt = (double)d / 1000.0;
    double b = f32(base);
    if (b != b) return base;
    if (is_vel) {
        double a = accel2(self);
        if (a == 0) return base;
        return to_f32(b + a * dt, base);
    }
    if (!vel) return base;
    double v = f32(*vel->v);
    if (v != v) return base;
    double a = accel2(vel);
    if (v == 0 && a == 0) return base;
    return to_f32(b + (v + 0.5 * a * dt) * dt, base);
}

/* how far a velocity prediction is from the matching position's movement this update */
static int vel_hint2(const fl_t *pos, uint32_t pred, int now_has, uint32_t now) {
    if (!pos || !now_has || !pos->t->has || !pos->pt->has || pos->t->v != now) return 0;
    int64_t d = (int64_t)pos->t->v - (int64_t)pos->pt->v;
    if (d <= 0 || d > 1000) return 0;
    double disp = ((double)f32(*pos->v) - (double)f32(*pos->pv)) / ((double)d / 1000.0);
    uint32_t db = to_f32(disp, pred);
    uint32_t a = ford(db), b = ford(pred);
    return 1 + bitlen32(a > b ? a - b : b - a) / 2;
}

static int grid_idx(uint32_t v, int32_t *idx) {
    float x = f32(v);
    if (!isfinite(x)) return 0;
    double r = nearbyint((double)x * 65536.0 / 360.0);
    if (r < -32768 || r > 32767) return 0;
    if (fbits((float)(r * (360.0 / 65536.0))) != v) return 0;
    *idx = (int32_t)r;
    return 1;
}
static inline int32_t wrap16(int32_t x) { return (int32_t)(int16_t)(uint16_t)(x & 0xFFFF); }

static void fl_store(fl_t *f, uint32_t v, int now_has, uint32_t now) {
    if (now_has) {
        *f->pv = *f->v;
        *f->pt = *f->t;
        *f->t = (slot_t){now, 1};
    }
    *f->v = v;
}

/* ------------------------------------------------------------------ records */

enum { K_RAW, K_SLOT, K_PREV, K_TEXT, K_ECF, K_PCF, K_FZERO, K_TRUNC, K_FLOAT, K_TRTIME, K_EINT, K_PINT,
       K_PARR, K_AREA, K_ENTBEGIN, K_SNAPEND, K_STRBEGIN };
enum { SLOT_STIME, SLOT_ACK, SLOT_CSEQ };

typedef struct {
    uint32_t v;     /* raw value read from / written to the message */
    uint32_t aux;   /* K_PREV prediction, K_SLOT which slot */
    uint16_t ctx;
    uint8_t n, kind;
    int16_t ent;    /* entity number, 1024 + playerstate slot, or -1 (also the model's aux) */
    int16_t field;  /* entity field index or playerstate name id */
    int16_t idx;    /* index in its net field table (playerstate) */
    uint8_t tag;    /* playerstate table: 0 normal, 1 pilot, 2 vehicle */
    uint8_t done;
} rec_t;

static rec_t *g_recs;
static size_t g_nrec, g_caprec;
static int g_ent2 = -1;
static const uint8_t *g_bytes; /* decoder: text/raw byte stream */
static size_t g_nbytes, g_bpos;
static buf_t g_bout;           /* encoder: text/raw byte stream */

/* deferred-float groups for phase 2 */
typedef struct {
    int ent;
    uint32_t of[ENT_COUNT];
    slot_t ov[ENT_COUNT];
    int *r;
    int nr, cap;
} grp_t;
static grp_t *G2;
static int g_ngrp, g_capgrp;
static int g_grp_of[1026];   /* current group per entity/playerstate this message, -1 none */

static void m2_p1(size_t i);

static uint32_t R2(int kind, int ctx, int n, int field, int idx, int tag, uint32_t aux) {
    if (g_nrec == g_caprec) {
        g_caprec = g_caprec ? g_caprec * 2 : 65536;
        g_recs = realloc(g_recs, g_caprec * sizeof *g_recs);
        if (!g_recs) die("out of memory");
    }
    if (g_nrec > (1u << 22)) fail("message too large");
    rec_t *r = &g_recs[g_nrec];
    r->kind = (uint8_t)kind;
    r->ctx = (uint16_t)ctx;
    r->n = (uint8_t)n;
    r->field = (int16_t)field;
    r->idx = (int16_t)idx;
    r->tag = (uint8_t)tag;
    r->aux = aux;
    r->ent = (int16_t)g_ent2;
    r->done = 0;
    r->v = 0;
    size_t i = g_nrec++;
    if (g_packing) {
        r->v = n ? br_read(g_rd, n) : 0;
        return r->v;
    }
    m2_p1(i);
    return g_recs[i].v;
}

/* ------------------------------------------------------------------ v2 parser (mirrors the v1 parser's reads) */

static void read_string2(int ctx, int limit, int big) {
    int n = 0;
    R2(K_STRBEGIN, ctx, 0, 0, 0, 0, 0);
    for (;;) {
        if (R2(K_TEXT, ctx, 8, 0, 0, 0, 0) == 0) break;
        n++;
        if (big ? n >= limit - 1 : n > limit - 1) break;
    }
}

static void read_delta_entity2(int num) {
    int saved = g_ent2;
    g_ent2 = num;
    R2(K_ENTBEGIN, 0, 0, 0, 0, 0, 0);
    if (R2(K_RAW, e_rm, 1, 0, 0, 0, 0)) { g_ent2 = saved; return; }
    if (!R2(K_RAW, e_nd, 1, 0, 0, 0, 0)) { g_ent2 = saved; return; }
    uint32_t lc = R2(K_RAW, e_lc, 8, 0, 0, 0, 0);
    if (lc > ENT_COUNT) fail("entity lc");
    for (uint32_t i = 0; i < lc; i++) {
        int bits = ENT_BITS[i];
        if (!R2(K_ECF, 0, 1, (int)i, 0, 0, 0)) continue;
        if (bits == 0) {
            if (!R2(K_RAW, e_z[i], 1, (int)i, 0, 0, 0)) {
                R2(K_FZERO, 0, 0, (int)i, 0, 0, 0);
                continue;
            }
            if (R2(K_RAW, e_f[i], 1, (int)i, 0, 0, 0) == 0) R2(K_TRUNC, e_t[i], FLOAT_INT_BITS, (int)i, 0, 3, 0);
            else R2(K_FLOAT, e_F[i], 32, (int)i, 0, 3, 0);
        } else if (R2(K_RAW, e_z[i], 1, (int)i, 0, 0, 0)) {
            if (i == 0) R2(K_TRTIME, e_v[0], 32, 0, 0, 0, 0);
            else R2(K_EINT, e_v[i], abs(bits), (int)i, 0, 0, 0);
        }
    }
    g_ent2 = saved;
}

static uint32_t read_delta_ps2(int vehicle, uint32_t from_veh) {
    int sl = vehicle ? 1 : 0;
    int saved = g_ent2;
    g_ent2 = 1024 + sl;
    int t = vehicle ? 2 : (R2(K_RAW, p_pilot, 1, 0, 0, 0, 0) ? 1 : 0);
    const int *bitsA = t == 0 ? PLAYER_BITS : t == 1 ? PILOT_BITS : VEHICLE_BITS;
    const int *nameA = t == 0 ? PLAYER_NAME : t == 1 ? PILOT_NAME : VEHICLE_NAME;
    int count = t == 0 ? PLAYER_COUNT : t == 1 ? PILOT_COUNT : VEHICLE_COUNT;
    pstag_t *T = &TAG[t];
    uint32_t veh = from_veh;
    uint32_t lc = R2(K_RAW, T->lc, 8, 0, 0, 0, 0);
    if ((int)lc > count) fail("ps lc");
    for (uint32_t i = 0; i < lc; i++) {
        int name = nameA[i], bits = bitsA[i];
        if (!R2(K_PCF, 0, 1, name, (int)i, t, 0)) continue;
        if (bits == 0) {
            if (R2(K_RAW, T->f[i], 1, name, (int)i, t, 0) == 0) R2(K_TRUNC, T->t[i], FLOAT_INT_BITS, name, (int)i, t, 0);
            else R2(K_FLOAT, T->F[i], 32, name, (int)i, t, 0);
        } else {
            uint32_t v = R2(K_PINT, T->v[i], abs(bits), name, (int)i, t, 0);
            if (name == PS_VEHICLENUM) veh = v;
        }
    }
    if (R2(K_RAW, T->arr, 1, 0, 0, 0, 0)) {
        static const int width[4] = {16, 16, 16, 32};
        for (int g = 0; g < 4; g++) {
            if (!R2(K_RAW, T->grp[g], 1, 0, 0, 0, 0)) continue;
            uint32_t mask = R2(K_RAW, T->grpm[g], 16, 0, 0, 0, 0);
            for (int i = 0; i < 16; i++)
                if (mask >> i & 1) {
                    int w = (g == 0 && i == STAT_WEAPONS) ? MAX_WEAPONS : width[g];
                    R2(K_PARR, T->grpi[g][i], w, g * 16 + i, 0, t, 0);
                }
        }
    }
    g_ent2 = saved;
    return veh;
}

static void parse_snapshot2(void) {
    p2_t *S = P2;
    R2(K_SLOT, s_time, 32, 0, 0, 0, SLOT_STIME);
    uint32_t dn = R2(K_RAW, s_delta, 8, 0, 0, 0, 0);
    R2(K_RAW, s_flags, 8, 0, 0, 0, 0);
    int64_t msgnum = S->seq;
    int64_t delta = dn == 0 ? -1 : msgnum - dn;
    int valid = 0;
    snap_t *old = NULL;
    if (delta <= 0) {
        valid = 1;
    } else {
        old = &S->snaps[delta & PACKET_MASK];
        if (!old->valid)
            while ((delta & PACKET_MASK) != (msgnum & PACKET_MASK) && !old->valid) {
                delta++;
                old = &S->snaps[delta & PACKET_MASK];
            }
        if (old->valid && old->messageNum == delta) valid = 1;
    }
    uint32_t alen = R2(K_RAW, s_alen, 8, 0, 0, 0, 0);
    for (uint32_t i = 0; i < alen; i++) R2(K_AREA, s_area, 8, (int)i, 0, 0, 0);
    uint32_t veh = read_delta_ps2(0, old ? old->vehnum : 0);
    if (veh) read_delta_ps2(1, 0);
    uint32_t prev = 0;
    for (;;) {
        g_ent2 = (int)prev; /* entity numbers: model context is the previous number */
        uint32_t num = R2(K_PREV, s_num, GENTITYNUM_BITS, 0, 0, 0, prev);
        g_ent2 = -1;
        if (num == MAX_GENTITIES - 1) break;
        prev = num;
        read_delta_entity2((int)num);
    }
    R2(K_SNAPEND, 0, 0, 0, 0, 0, 0);
    if (valid) {
        int64_t o = S->snap_msg + 1;
        if (msgnum - o >= PACKET_MASK + 1) o = msgnum - PACKET_MASK;
        for (; o < msgnum; o++) {
            snap_t *s = &S->snaps[o & PACKET_MASK];
            if (s->valid) SET(s->valid, 0);
        }
        SET(S->snaps[msgnum & PACKET_MASK], ((snap_t){1, 0, msgnum, veh, 0}));
        SET(S->snap_msg, msgnum);
    }
}

static void parse_gamestate2(void) {
    p2_t *S = P2;
    for (int i = 0; i <= PACKET_MASK; i++) SET(S->snaps[i], ((snap_t){0, 0, 0, 0, 0}));
    SET(S->snap_msg, (int64_t)0);
    R2(K_SLOT, g_cseq, 32, 0, 0, 0, SLOT_CSEQ);
    uint32_t prev = 0xFFFFFFFFu;
    for (;;) {
        uint32_t cmd = R2(K_RAW, g_cmd, 8, 0, 0, 0, 0);
        if (cmd == SVC_EOF) break;
        if (cmd == SVC_CONFIGSTRING) {
            prev = R2(K_PREV, g_csi, 16, 0, 0, 0, (prev + 1) & 0xFFFF);
            read_string2(g_cs, 8192, 1);
        } else if (cmd == SVC_BASELINE) {
            read_delta_entity2((int)R2(K_RAW, g_bnum, GENTITYNUM_BITS, 0, 0, 0, 0));
        } else {
            fail("bad gamestate command");
        }
    }
    R2(K_RAW, g_client, 32, 0, 0, 0, 0);
    R2(K_RAW, g_feed, 32, 0, 0, 0, 0);
    R2(K_RAW, g_rmg, 16, 0, 0, 0, 0);
}

static void parse_message2(void) {
    g_ent2 = -1;
    R2(K_SLOT, m_ack, 32, 0, 0, 0, SLOT_ACK);
    for (;;) {
        uint32_t cmd = R2(K_RAW, m_cmd, 8, 0, 0, 0, 0);
        if (cmd == SVC_EOF) return;
        switch (cmd) {
        case SVC_NOP:
        case SVC_MAPCHANGE:
            break;
        case SVC_SERVERCOMMAND:
            R2(K_SLOT, c_seq, 32, 0, 0, 0, SLOT_CSEQ);
            read_string2(c_str, 1024, 0);
            break;
        case SVC_SNAPSHOT:
            parse_snapshot2();
            break;
        case SVC_GAMESTATE:
            parse_gamestate2();
            break;
        case SVC_SETGAME:
            for (int i = 0; i < 64; i++)
                if (R2(K_TEXT, m_game, 8, 0, 0, 0, 0) == 0) break;
            break;
        default:
            fail("unsupported command");
        }
    }
}

/* ------------------------------------------------------------------ encrypted spec info (base_enhanced) */

/*
 * base_enhanced (NEWMOD_SUPPORT) sends spectator/teammate info as ChaCha20 ciphertext under a
 * random per-round key, packed seven bits per character, and publishes the key at intermission:
 *   kls -1 -1 encs <proto> <seq> <team> <part> "<packed>"   nonce = team, counter = (seq*4 + part)*8
 *   kls -1 -1 encb <proto> <seq> "<packed>"                 nonce = 0x5342, counter = seq*13
 *   kls -1 -1 enck <proto> "<64 hex key>"
 * (game/g_main.c, game/g_specbatch.c, game/crypto.c). Ciphertext does not compress; the plaintext
 * does, by about 60x. So the packer stores the plaintext and the unpacker re-encrypts it. XOR is its
 * own inverse, so this is exact for any key, nonce or counter: they only decide how well it packs.
 * The keys of the whole file go in the container header; each message uses the first enck after it.
 */

static void chacha20_xor(uint8_t *buf, size_t n, const uint8_t key[32], uint64_t nonce, uint64_t ctr) {
    uint32_t k[8], st[16], x[16];
    for (int i = 0; i < 8; i++) k[i] = rd32(key + 4 * i);
    for (size_t off = 0; off < n; off += 64, ctr++) {
        st[0] = 0x61707865; st[1] = 0x3320646e; st[2] = 0x79622d32; st[3] = 0x6b206574;
        memcpy(st + 4, k, 32);
        st[12] = (uint32_t)ctr; st[13] = (uint32_t)(ctr >> 32);
        st[14] = (uint32_t)nonce; st[15] = (uint32_t)(nonce >> 32);
        memcpy(x, st, sizeof x);
#define CQR(a, b, c, d)                                                \
    x[a] += x[b]; x[d] ^= x[a]; x[d] = (x[d] << 16) | (x[d] >> 16); \
    x[c] += x[d]; x[b] ^= x[c]; x[b] = (x[b] << 12) | (x[b] >> 20); \
    x[a] += x[b]; x[d] ^= x[a]; x[d] = (x[d] << 8) | (x[d] >> 24);  \
    x[c] += x[d]; x[b] ^= x[c]; x[b] = (x[b] << 7) | (x[b] >> 25);
        for (int r = 0; r < 10; r++) {
            CQR(0, 4, 8, 12) CQR(1, 5, 9, 13) CQR(2, 6, 10, 14) CQR(3, 7, 11, 15)
            CQR(0, 5, 10, 15) CQR(1, 6, 11, 12) CQR(2, 7, 8, 13) CQR(3, 4, 9, 14)
        }
#undef CQR
        for (int i = 0; i < 16; i++) {
            uint32_t w = x[i] + st[i];
            for (int b = 0; b < 4 && off + 4 * i + b < n; b++) buf[off + 4 * i + b] ^= (uint8_t)(w >> (8 * b));
        }
    }
}

/* Crypto_Pack7Bit: MSB first, every char 0x80 | 7 bits, last char zero-padded */
static size_t pack7(const uint8_t *in, size_t n, uint8_t *out) {
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        acc = (acc << 8) | in[i];
        bits += 8;
        while (bits >= 7) {
            bits -= 7;
            out[o++] = (uint8_t)(0x80 | ((acc >> bits) & 0x7F));
        }
    }
    if (bits > 0) out[o++] = (uint8_t)(0x80 | ((acc << (7 - bits)) & 0x7F));
    return o;
}
static size_t unpack7(const uint8_t *in, size_t m, uint8_t *out) {
    uint32_t acc = 0;
    int bits = 0;
    size_t o = 0;
    for (size_t i = 0; i < m; i++) {
        acc = (acc << 7) | (in[i] & 0x7F);
        bits += 7;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (uint8_t)(acc >> bits);
        }
    }
    return o;
}

/* "kls -1 -1 encs P S T N \"" or "kls -1 -1 encb P S \"": the string so far, ending in the opening quote */
static int spec_header(const uint8_t *s, int n, uint64_t *nonce, uint64_t *ctr) {
    static const char pre[] = "kls -1 -1 enc";
    int pl = (int)sizeof pre - 1;
    if (n < pl + 4 || memcmp(s, pre, pl) || s[n - 1] != '"' || s[n - 2] != ' ') return 0;
    int kind = s[pl], want = kind == 's' ? 4 : kind == 'b' ? 2 : 0;
    if (!want || s[pl + 1] != ' ') return 0;
    uint64_t v[4] = {0, 0, 0, 0};
    int p = pl + 2;
    for (int k = 0; k < want; k++) {
        int d = 0;
        while (p < n && s[p] >= '0' && s[p] <= '9' && d < 9) v[k] = v[k] * 10 + (uint64_t)(s[p++] - '0'), d++;
        if (!d || p >= n || s[p] != ' ') return 0;
        p++;
    }
    if (p != n - 1) return 0;
    if (kind == 's') { *nonce = v[2]; *ctr = (v[1] * 4 + v[3]) * 8; }
    else { *nonce = 0x5342; *ctr = v[1] * 13; }
    return 1;
}

#define MAXKEYS 64
#define SPEC_MAXBIN 1024
static uint8_t g_keys[MAXKEYS][32];
static int g_nkeys;
static int64_t g_enck_at[MAXKEYS * 4]; /* command index of each enck seen by the pre-scan */
static int g_enck_key[MAXKEYS * 4], g_nenck;
static int64_t g_cmdidx;          /* c.str strings seen so far */
static uint8_t g_sbuf[1100];      /* current c.str string */
static int g_slen;
static uint8_t g_q[1200];         /* decoder: re-encrypted payload chars still to hand out */
static int g_qlen, g_qpos;

static int hexval(int c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}
/* pre-scan: one finished c.str string */
static void scan_string(const uint8_t *s, int n, int64_t idx) {
    static const char pre[] = "kls -1 -1 enck ";
    int pl = (int)sizeof pre - 1;
    if (n < pl + 67 || memcmp(s, pre, pl)) return;
    int p = pl;
    while (p < n && s[p] >= '0' && s[p] <= '9') p++;
    if (p == pl || p + 67 != n || s[p] != ' ' || s[p + 1] != '"' || s[n - 1] != '"') return;
    uint8_t key[32];
    for (int i = 0; i < 32; i++) {
        int a = hexval(s[p + 2 + 2 * i]), b = hexval(s[p + 3 + 2 * i]);
        if (a < 0 || b < 0) return;
        key[i] = (uint8_t)(a << 4 | b);
    }
    int k;
    for (k = 0; k < g_nkeys; k++)
        if (!memcmp(g_keys[k], key, 32)) break;
    if (k == g_nkeys) {
        if (g_nkeys == MAXKEYS) return;
        memcpy(g_keys[g_nkeys++], key, 32);
    }
    if (g_nenck == MAXKEYS * 4) return;
    g_enck_at[g_nenck] = idx;
    g_enck_key[g_nenck++] = k;
}
static int key_for(int64_t idx) {
    for (int i = 0; i < g_nenck; i++)
        if (g_enck_at[i] > idx) return g_enck_key[i];
    return -1;
}

/* at the opening quote of a spec-info payload (record i). Encoder: write a flag byte, and when the
   payload can be rebuilt exactly, its plaintext; the payload's own records are then not written.
   Decoder: the reverse, queueing the rebuilt payload chars for the following records. */
static void spec_payload(size_t i, uint64_t nonce, uint64_t ctr) {
    uint8_t bin[SPEC_MAXBIN + 8], chk[1100];
    if (AC.dec) {
        if (g_bpos >= g_nbytes) fail("byte stream exhausted");
        int flag = g_bytes[g_bpos++];
        if (!flag) return;
        if (flag > g_nkeys || g_bpos + 2 > g_nbytes) fail("bad spec info entry");
        size_t L = g_bytes[g_bpos] | (size_t)g_bytes[g_bpos + 1] << 8;
        g_bpos += 2;
        if (L == 0 || L > SPEC_MAXBIN || g_bpos + L > g_nbytes) fail("bad spec info entry");
        memcpy(bin, g_bytes + g_bpos, L);
        g_bpos += L;
        chacha20_xor(bin, L, g_keys[flag - 1], nonce, ctr);
        g_qlen = (int)pack7(bin, L, g_q);
        g_qpos = 0;
        return;
    }
    int k = key_for(g_cmdidx);
    size_t j = i + 1, m = 0;
    while (j < g_nrec && g_recs[j].kind == K_TEXT && g_recs[j].v >= 0x80 && m < sizeof chk) chk[m++] = (uint8_t)g_recs[j++].v;
    int ok = k >= 0 && m > 0 && j + 1 < g_nrec && g_recs[j].kind == K_TEXT && g_recs[j].v == '"' &&
             g_recs[j + 1].kind == K_TEXT && g_recs[j + 1].v == 0;
    size_t L = 0;
    if (ok) {
        L = unpack7(chk, m, bin);
        uint8_t re[1100];
        ok = L > 0 && L <= SPEC_MAXBIN && pack7(bin, L, re) == m && !memcmp(re, chk, m);
    }
    if (!ok) {
        buf_byte(&g_bout, 0);
        return;
    }
    chacha20_xor(bin, L, g_keys[k], nonce, ctr);
    buf_byte(&g_bout, (uint8_t)(k + 1));
    buf_byte(&g_bout, (uint8_t)L);
    buf_byte(&g_bout, (uint8_t)(L >> 8));
    buf_add(&g_bout, bin, L);
    for (size_t t = i + 1; t < i + 1 + m; t++) g_recs[t].done = 2;
}

/* ------------------------------------------------------------------ phase 1 */

static grp_t *new_group(int ent) {
    if (g_ngrp == g_capgrp) {
        int nc = g_capgrp ? g_capgrp * 2 : 2048;
        G2 = realloc(G2, nc * sizeof *G2);
        if (!G2) die("out of memory");
        memset(G2 + g_capgrp, 0, (nc - g_capgrp) * sizeof *G2);
        g_capgrp = nc;
    }
    grp_t *g = &G2[g_ngrp];
    g->ent = ent;
    g->nr = 0;
    if (ent < 1024) {
        memcpy(g->of, M->ef[ent], sizeof g->of);
        memcpy(g->ov, M->ev[ent], sizeof g->ov);
    }
    g_grp_of[ent] = g_ngrp++;
    return g;
}

static void group_add(int ent, int ri) {
    int gi = g_grp_of[ent];
    grp_t *g = gi >= 0 ? &G2[gi] : new_group(ent);
    if (g->nr == g->cap) {
        g->cap = g->cap ? g->cap * 2 : 16;
        g->r = realloc(g->r, g->cap * sizeof *g->r);
        if (!g->r) die("out of memory");
    }
    g->r[g->nr++] = ri;
}

static void rec_now(const rec_t *r, int *has, uint32_t *now) {
    if (r->ent < 1024) { *has = (int)M->ev[r->ent][0].has; *now = M->ev[r->ent][0].v; }
    else { int sl = r->ent - 1024; *has = (int)M->pv[sl][PS_COMMANDTIME].has; *now = M->pv[sl][PS_COMMANDTIME].v; }
}
static fl_t rec_fl(const rec_t *r) { return r->ent < 1024 ? ent_fl(r->ent, r->field) : ps_fl(r->ent - 1024, r->field); }

static slot_t *slot_of(uint32_t which) {
    return which == SLOT_STIME ? &M->s_time : which == SLOT_ACK ? &M->m_ack : &M->c_seq;
}

static void m2_p1(size_t i) {
    rec_t *r = &g_recs[i];
    int dec = AC.dec;
    switch (r->kind) {
    case K_RAW:
        r->v = acval(r->ctx, r->n, r->v, r->ent, 0);
        break;
    case K_SLOT: {
        slot_t *s = slot_of(r->aux);
        r->v = acpred(r->ctx, 32, r->v, s->v, -1, 0);
        *s = (slot_t){r->v, 1};
        break;
    }
    case K_AREA: {
        slot_t *s = &M->area[r->field];
        r->v = acpred(r->ctx, 8, r->v, s->v, -1, 0);
        *s = (slot_t){r->v, 1};
        break;
    }
    case K_PREV:
        r->v = acpred(r->ctx, r->n, r->v, r->aux, r->ent, 0);
        break;
    case K_STRBEGIN:
        g_slen = 0;
        g_qlen = g_qpos = 0;
        if (r->ctx == c_str) g_cmdidx++;
        break;
    case K_TEXT: {
        if (dec) {
            if (g_qpos < g_qlen) r->v = g_q[g_qpos++];
            else {
                if (g_bpos >= g_nbytes) fail("byte stream exhausted");
                r->v = g_bytes[g_bpos++];
            }
        } else if (r->done != 2) {
            buf_byte(&g_bout, (uint8_t)r->v);
        }
        uint64_t nonce, ctr;
        if (r->ctx == c_str && g_slen < (int)sizeof g_sbuf) {
            g_sbuf[g_slen++] = (uint8_t)r->v;
            if (r->v == '"' && spec_header(g_sbuf, g_slen, &nonce, &ctr)) spec_payload(i, nonce, ctr);
        }
        break;
    }
    case K_ECF: {
        uint8_t *p = &M->ec[r->ent][r->field];
        r->v = acval(e_c[r->field][*p], 1, r->v, r->ent, 0);
        *p = (uint8_t)r->v;
        break;
    }
    case K_PCF: {
        int sl = r->ent - 1024;
        uint8_t *p = &M->pc[sl][r->field];
        r->v = acval(TAG[r->tag].c[r->idx][*p], 1, r->v, r->ent, 0);
        *p = (uint8_t)r->v;
        break;
    }
    case K_FZERO:
        M->ef[r->ent][r->field] = 0;
        break;
    case K_TRUNC: {
        fl_t self = rec_fl(r);
        int has; uint32_t now;
        rec_now(r, &has, &now);
        uint32_t p = 4096;
        double x = f32(*self.v);
        if (x == x && fabs(x) < 4096 && x == (double)(int64_t)x) p = (uint32_t)((int64_t)x + 4096);
        r->v = acpred(r->ctx, FLOAT_INT_BITS, r->v, p, r->ent, 0);
        fl_store(&self, fbits((float)((int)r->v - 4096)), has, now);
        break;
    }
    case K_FLOAT: {
        fl_t self = rec_fl(r);
        int gctx = r->ent < 1024 ? e_G[r->field] : TG[r->tag][r->idx];
        int actx = r->ent < 1024 ? e_A[r->field] : TA[r->tag][r->idx];
        int32_t gp = 0, idx = 0;
        if (!grid_idx(*self.v, &gp)) gp = 0;
        int g = dec ? 0 : grid_idx(r->v, &idx);
        g = (int)acval(gctx, 1, (uint32_t)g, r->ent, 0);
        if (g) {
            uint32_t z = dec ? 0 : zig((uint32_t)(idx - gp) & 0xFFFF, 16);
            z = acval(actx, 16, z, r->ent, 0);
            if (dec) {
                idx = wrap16(gp + (int32_t)unzig(z, 16));
                r->v = fbits((float)((double)idx * (360.0 / 65536.0)));
            }
            int has; uint32_t now;
            rec_now(r, &has, &now);
            fl_store(&self, r->v, has, now);
            r->done = 1;
        } else {
            group_add(r->ent, (int)i);
            r = &g_recs[i];
        }
        break;
    }
    case K_TRTIME: {
        int num = r->ent;
        uint32_t p = M->ev[num][0].v;
        if (M->ev0t[num].has && M->s_time.has) p += M->s_time.v - M->ev0t[num].v;
        r->v = acpred(r->ctx, 32, r->v, p, num, 0);
        M->ev[num][0] = (slot_t){r->v, 1};
        M->ev0t[num] = (slot_t){M->s_time.v, M->s_time.has};
        break;
    }
    case K_EINT: {
        slot_t *s = &M->ev[r->ent][r->field];
        r->v = acpred(r->ctx, r->n, r->v, s->v, r->ent, 0);
        *s = (slot_t){r->v, 1};
        break;
    }
    case K_PINT: {
        slot_t *s = &M->pv[r->ent - 1024][r->field];
        r->v = acpred(r->ctx, r->n, r->v, s->v, r->ent, 0);
        *s = (slot_t){r->v, 1};
        break;
    }
    case K_PARR: {
        slot_t *s = &M->parr[r->ent - 1024][r->field / 16][r->field % 16];
        r->v = acpred(r->ctx, r->n, r->v, s->v, r->ent, 0);
        *s = (slot_t){r->v, 1};
        break;
    }
    case K_ENTBEGIN:
        new_group(r->ent);
        break;
    case K_SNAPEND:
        M->snap_end = 1;
        break;
    }
}

/* ------------------------------------------------------------------ phase 2 */

static void code_float_default(rec_t *r) {
    fl_t self = rec_fl(r), vel, pos;
    int has; uint32_t now;
    rec_now(r, &has, &now);
    int vi, isv, bi, Fctx;
    if (r->ent < 1024) {
        vi = ENT_EXTRAP[r->field]; isv = ENT_ISVEL[r->field]; bi = ENT_POSOF[r->field]; Fctx = e_F[r->field];
        if (vi >= 0) vel = ent_fl(r->ent, vi);
        if (bi >= 0) pos = ent_fl(r->ent, bi);
    } else {
        int sl = r->ent - 1024;
        vi = PS_EXTRAP[r->field]; isv = PS_ISVEL[r->field]; bi = PS_POSOF[r->field]; Fctx = TAG[r->tag].F[r->idx];
        if (vi >= 0) vel = ps_fl(sl, vi);
        if (bi >= 0) pos = ps_fl(sl, bi);
    }
    uint32_t pred = float_pred2(&self, vi >= 0 ? &vel : NULL, isv, has, now);
    int hint = vel_hint2(bi >= 0 ? &pos : NULL, pred, has, now);
    r->v = acfloat(Fctx, r->v, pred, r->ent, hint);
    fl_store(&self, r->v, has, now);
    r->done = 1;
}

/* a float with a given prediction and context */
static void code_float_with(rec_t *r, uint32_t pred, int ctx, int hint) {
    fl_t self = rec_fl(r);
    int has; uint32_t now;
    rec_now(r, &has, &now);
    r->v = acfloat(ctx, r->v, pred, r->ent, hint);
    fl_store(&self, r->v, has, now);
    r->done = 1;
}

static rec_t *grp_find(grp_t *g, int field) {
    for (int k = 0; k < g->nr; k++)
        if (g_recs[g->r[k]].field == field && !g_recs[g->r[k]].done) return &g_recs[g->r[k]];
    return NULL;
}

typedef struct { double vx, vy, dx, dy; } simres_t;

static simres_t ph_sim(double vx, double vy, double y0, double y1, double md, double spd, double dtms, int ground,
                       double step, int keys) {
    int n = (int)floor(dtms / step + 0.5);
    if (n < 1) n = 1;
    if (n > 64) n = 64;
    double ft = dtms / n / 1000.0;
    double dyaw = fmod(y1 - y0 + 540.0, 360.0) - 180.0;
    simres_t r = {vx, vy, 0, 0};
    for (int k = 0; k < n; k++) {
        if (ground) {
            double sp = sqrt(r.vx * r.vx + r.vy * r.vy);
            if (sp < 1) {
                r.vx = 0;
                r.vy = 0;
            } else {
                double ctl = sp < 100 ? 100 : sp;
                double ns = sp - ctl * 6 * ft;
                if (ns < 0) ns = 0;
                ns /= sp;
                r.vx *= ns;
                r.vy *= ns;
            }
        }
        if (keys) {
            double ang = (y0 + dyaw * (k + 1) / n + md * 45.0) * (3.14159265358979323846 / 180.0);
            double wx = d_cos(ang), wy = d_sin(ang);
            double add = spd - (r.vx * wx + r.vy * wy);
            if (add > 0) {
                double a = (ground ? 10 : 1) * ft * spd;
                if (a > add) a = add;
                r.vx += a * wx;
                r.vy += a * wy;
            }
        }
        r.dx += r.vx * ft;
        r.dy += r.vy * ft;
    }
    return r;
}

static void code_rest_default(grp_t *g) {
    for (int k = 0; k < g->nr; k++)
        if (!g_recs[g->r[k]].done) code_float_default(&g_recs[g->r[k]]);
}

/* players: pmove-style velocity, then position along the simulated path */
static void process_player(grp_t *g) {
    int num = g->ent;
    const uint32_t *of = g->of;
    const slot_t *ov = g->ov;
    const uint32_t *nf = M->ef[num];
    const slot_t *nv = M->ev[num];
    phent_t *P = &M->phe[num];
    rec_t *r_vz = grp_find(g, I_VZ), *r_vx = grp_find(g, I_VX), *r_vy = grp_find(g, I_VY);
    rec_t *r_px = grp_find(g, I_PX), *r_py = grp_find(g, I_PY), *r_pz = grp_find(g, I_PZ);
    /* everything but the six physics fields first, so their new values are known */
    for (int k = 0; k < g->nr; k++) {
        rec_t *r = &g_recs[g->r[k]];
        if (r->done) continue;
        if (r == r_vz || r == r_vx || r == r_vy || r == r_px || r == r_py || r == r_pz) continue;
        code_float_default(r);
    }
    if (!ov[I_T].has || !nv[I_T].has) {
        P->pv_has = 0;
        code_rest_default(g);
        return;
    }
    int64_t dti = (int64_t)nv[I_T].v - (int64_t)ov[I_T].v;
    double ovx = f32(of[I_VX]), ovy = f32(of[I_VY]), ovz = f32(of[I_VZ]);
    if (dti <= 0 || dti > 200) {
        P->pvx = ovx; P->pvy = ovy; P->pvz = ovz; P->pvt = ov[I_T].v; P->pv_has = 0;
        code_rest_default(g);
        return;
    }
    double dtms = (double)dti, dt = dtms / 1000.0;
    int g0 = ov[I_GND].v != 1023, g1 = nv[I_GND].v != 1023;
    int reg = (g0 && g1) ? 0 : (!g0 && !g1) ? 1 : 2;
    double ax = 0, ay = 0, az = 0;
    if (P->pv_has) {
        int64_t d0 = (int64_t)ov[I_T].v - P->pvt;
        if (d0 > 0 && d0 <= 200) {
            ax = (ovx - P->pvx) / (d0 / 1000.0);
            ay = (ovy - P->pvy) / (d0 / 1000.0);
            az = (ovz - P->pvz) / (d0 / 1000.0);
        }
    }
    /* vz */
    if (r_vz) {
        double p = reg == 1 ? ovz - M->ph_g * dt : ovz + az * dt;
        code_float_with(r_vz, to_f32(p, of[I_VZ]), ph_c[4][reg], 1 + reg);
    }
    double nvz = f32(nf[I_VZ]);
    if (reg == 1) {
        double gg = -(nvz - ovz) / dt;
        double gr = floor(gg + 0.5);
        if (gr >= 100 && gr <= 2000 && fabs(gg - gr) < 0.01) M->ph_g = gr;
    }
    /* horizontal velocity */
    double y0 = f32(of[I_YAW]), y1 = f32(nf[I_YAW]), md = f32(nf[I_MD]), spd = f32(nf[I_SPEED]);
    int bs = 0;
    for (int s = 1; s < NSTEP; s++)
        if (P->ema[s] < P->ema[bs]) bs = s;
    simres_t H[NSTEP][NHYP];
    for (int s = 0; s < NSTEP; s++) {
        H[s][0] = ph_sim(ovx, ovy, y0, y1, md, spd, dtms, 1, STEPS[s], 1);
        H[s][1] = ph_sim(ovx, ovy, y0, y1, md, spd, dtms, 0, STEPS[s], 1);
        H[s][2] = ph_sim(ovx, ovy, y0, y1, md, spd, dtms, 1, STEPS[s], 0);
        H[s][3] = (simres_t){ovx, ovy, ovx * dt, ovy * dt};
        double bx = ovx + ax * dt, by = ovy + ay * dt;
        H[s][4] = (simres_t){bx, by, (ovx + bx) / 2 * dt, (ovy + by) / 2 * dt};
    }
    int h = P->besth[reg];
    simres_t *C = &H[bs][h];
    {
        double tx = 0, ty = 0;
        if (h <= 1) {
            double dyaw = fmod(y1 - y0 + 540.0, 360.0) - 180.0;
            double ang = (y0 + dyaw / 2 + md * 45.0) * (3.14159265358979323846 / 180.0);
            tx = -d_sin(ang);
            ty = d_cos(ang);
        } else if (h == 2) {
            double sp = sqrt(ovx * ovx + ovy * ovy);
            if (sp > 1) { tx = ovx / sp; ty = ovy / sp; }
        }
        int xfirst = fabs(tx) >= fabs(ty);
        int alt = h == 0 ? 2 : h == 1 ? 3 : h == 2 ? 0 : h == 3 ? 1 : (reg == 0 ? 0 : 1);
        uint32_t dvg = orddist(to_f32(C->vx, 0), to_f32(H[bs][alt].vx, 0)) | orddist(to_f32(C->vy, 0), to_f32(H[bs][alt].vy, 0));
        int hint = 8 + (reg * NHYP + h) * 6 + (bitlen32(dvg) + 5) / 6;
        uint32_t px = to_f32(C->vx, of[I_VX]), py = to_f32(C->vy, of[I_VY]);
        double cang = (y1 + md * 45.0) * (3.14159265358979323846 / 180.0), cwx = d_cos(cang), cwy = d_sin(cang);
        int cxfirst = fabs(cwy) >= fabs(cwx);
        if (P->clamp[reg] && r_vx && r_vy) {
            hint = 250 + reg;
            if (cxfirst) {
                code_float_with(r_vx, px, ph_c[0][reg], hint);
                double nvx_ = f32(r_vx->v);
                code_float_with(r_vy, to_f32((spd - nvx_ * cwx) / cwy, py), ph_cc[reg], hint);
            } else {
                code_float_with(r_vy, py, ph_c[0][reg], hint);
                double nvy_ = f32(r_vy->v);
                code_float_with(r_vx, to_f32((spd - nvy_ * cwy) / cwx, px), ph_cc[reg], hint);
            }
        } else if ((tx == 0 && ty == 0) || !r_vx || !r_vy) {
            if (r_vx) code_float_with(r_vx, px, ph_c[2][reg], hint);
            if (r_vy) code_float_with(r_vy, py, ph_c[3][reg], hint);
        } else if (xfirst) {
            code_float_with(r_vx, px, ph_c[0][reg], hint);
            double rx = (double)f32(r_vx->v) - (double)f32(px);
            code_float_with(r_vy, to_f32(C->vy + rx * ty / tx, py), ph_c[1][reg], hint);
        } else {
            code_float_with(r_vy, py, ph_c[0][reg], hint);
            double ry = (double)f32(r_vy->v) - (double)f32(py);
            code_float_with(r_vx, to_f32(C->vx + ry * tx / ty, px), ph_c[1][reg], hint);
        }
    }
    double nvx = f32(nf[I_VX]), nvy = f32(nf[I_VY]);
    {
        double cang = (y1 + md * 45.0) * (3.14159265358979323846 / 180.0), cwx = d_cos(cang), cwy = d_sin(cang);
        uint32_t e = fabs(cwy) >= fabs(cwx) ? orddist(nf[I_VY], to_f32((spd - nvx * cwx) / cwy, 0))
                                            : orddist(nf[I_VX], to_f32((spd - nvy * cwy) / cwx, 0));
        P->clamp[reg] = bitlen32(e) <= 5;
    }
    double herr[NSTEP][NHYP];
    for (int s = 0; s < NSTEP; s++)
        for (int hh = 0; hh < NHYP; hh++)
            herr[s][hh] = bitlen32(orddist(nf[I_VX], to_f32(H[s][hh].vx, of[I_VX]))) +
                          bitlen32(orddist(nf[I_VY], to_f32(H[s][hh].vy, of[I_VY])));
    int bh = 0;
    for (int k = 1; k < NHYP; k++)
        if (herr[bs][k] < herr[bs][bh]) bh = k;
    /* position */
    {
        simres_t *B = &H[bs][bh];
        double opx = f32(of[I_PX]), opy = f32(of[I_PY]), opz = f32(of[I_PZ]);
        int ph_hint = 100 + reg * 8 + (int)(herr[bs][bh] / 8 > 7 ? 7 : herr[bs][bh] / 8);
        if (r_px) code_float_with(r_px, to_f32(opx + B->dx + (nvx - B->vx) * dt / 2, of[I_PX]), ph_c[5][reg], ph_hint);
        if (r_py) code_float_with(r_py, to_f32(opy + B->dy + (nvy - B->vy) * dt / 2, of[I_PY]), ph_c[6][reg], ph_hint);
        double pz = reg == 0 && nvz == 0 && ovz == 0 ? opz : opz + (ovz + nvz) / 2 * dt;
        if (r_pz) code_float_with(r_pz, to_f32(pz, of[I_PZ]), ph_c[7][reg], ph_hint);
    }
    for (int s = 0; s < NSTEP; s++) {
        double m = herr[s][0];
        for (int k = 1; k < 3; k++)
            if (herr[s][k] < m) m = herr[s][k];
        P->ema[s] += (m - P->ema[s]) * 0.05;
    }
    P->besth[reg] = bh;
    P->pvx = ovx; P->pvy = ovy; P->pvz = ovz; P->pvt = ov[I_T].v; P->pv_has = 1;
    code_rest_default(g);
}

/* other entities: positions that copy the playerstate origin or a player's position */
static void process_other(grp_t *g) {
    int num = g->ent;
    uint32_t psx = M->pf[0][2], psy = M->pf[0][1];
    float psz = f32(M->pf[0][5]) + (float)(int8_t)M->pv[0][PS_VIEWHEIGHT_NAME].v;
    int k = M->o2k[num] - 1;
    for (int j = 0; j < g->nr; j++) {
        rec_t *r = &g_recs[g->r[j]];
        if (r->done) continue;
        int f = r->field;
        if (M->psmatch[num] && f == I_PX) code_float_with(r, psx, ph_ci[0], 0);
        else if (M->psmatch[num] && f == I_PY) code_float_with(r, psy, ph_ci[1], 0);
        else if (M->psmatch[num] && f == I_PZ) code_float_with(r, fbits(psz), ph_ci[2], 0);
        else if (k >= 0 && f == I_O2X) code_float_with(r, M->ef[k][I_PX], ph_ci[3], 0);
        else if (k >= 0 && f == I_O2Y) code_float_with(r, M->ef[k][I_PY], ph_ci[4], 0);
        else if (k >= 0 && f == I_O2Z) code_float_with(r, fbits(f32(M->ef[k][I_PZ]) + M->o2off[num]), ph_ci[5], 0);
        else code_float_default(r);
    }
    const uint32_t *nf = M->ef[num];
    M->psmatch[num] = nf[I_PX] == psx && nf[I_PY] == psy && psx != 0;
    if (nf[I_O2X] != 0 && (k < 0 || M->ef[k][I_PX] != nf[I_O2X] || M->ef[k][I_PY] != nf[I_O2Y])) {
        k = -1;
        for (int j = 0; j < 32; j++)
            if (M->ev[j][I_ETYPE].v == 1 && M->ef[j][I_PX] == nf[I_O2X] && M->ef[j][I_PY] == nf[I_O2Y]) { k = j; break; }
    }
    M->o2k[num] = (int16_t)(k + 1);
    if (k >= 0) M->o2off[num] = (float)floor(f32(nf[I_O2Z]) - f32(M->ef[k][I_PZ]) + 0.5);
}

/* playerstate: a spectator's origin copies the followed player's position */
static void process_ps(grp_t *g) {
    int sl = g->ent - 1024;
    int k = M->follow;
    for (int j = 0; j < g->nr; j++) {
        rec_t *r = &g_recs[g->r[j]];
        if (r->done) continue;
        if (sl == 0 && k >= 0 && r->field == 2) code_float_with(r, M->ef[k][I_PX], ph_cp[0], 0);
        else if (sl == 0 && k >= 0 && r->field == 1) code_float_with(r, M->ef[k][I_PY], ph_cp[1], 0);
        else if (sl == 0 && k >= 0 && r->field == 5) code_float_with(r, M->ef[k][I_PZ], ph_cp[2], 0);
        else code_float_default(r);
    }
}

static void follow_update(void) {
    int k = M->follow;
    if (k < 0 || M->ef[k][I_PX] != M->pf[0][2] || M->ef[k][I_PY] != M->pf[0][1]) {
        k = -1;
        for (int j = 0; j < 32; j++)
            if (M->ev[j][I_ETYPE].v == 1 && M->ef[j][I_PX] == M->pf[0][2] && M->ef[j][I_PY] == M->pf[0][1]) { k = j; break; }
    }
    M->follow = k;
}

static void m2_p2(void) {
    for (int i = 0; i < g_ngrp; i++)
        if (G2[i].ent < 1024 && M->ev[G2[i].ent][I_ETYPE].v == 1) process_player(&G2[i]);
    for (int sl = 0; sl < 2; sl++)
        for (int i = 0; i < g_ngrp; i++)
            if (G2[i].ent == 1024 + sl) process_ps(&G2[i]);
    if (M->snap_end) follow_update();
    for (int i = 0; i < g_ngrp; i++)
        if (G2[i].ent < 1024 && M->ev[G2[i].ent][I_ETYPE].v != 1) process_other(&G2[i]);
    M->snap_end = 0;
}

static void msg_begin(void) {
    g_nrec = 0;
    g_ngrp = 0;
    for (int i = 0; i < 1026; i++) g_grp_of[i] = -1;
}

/* ------------------------------------------------------------------ pack / unpack v2 */

static void v2_begin(void) {
    model_reset();
    M = xcalloc(sizeof *M);
    P2 = xcalloc(sizeof *P2);
    M->ph_g = 800.0;
    M->follow = -1;
    g_cmdidx = -1;
    g_slen = g_qlen = g_qpos = 0;
}
static void v2_end(void) {
    free(M);
    free(P2);
    M = NULL;
    P2 = NULL;
}

static int try_parse2(void) {
    if (setjmp(fail_jmp)) return 0;
    parse_message2();
    return 1;
}

/* encoder pre-pass: parse every message once to find the enck keys and where they are */
static void prescan_keys(const uint8_t *data, size_t size) {
    g_nkeys = g_nenck = 0;
    uint8_t *pad = xmalloc(size + 16);
    memcpy(pad, data, size);
    memset(pad + size, 0, 16);
    size_t pos = 0;
    int64_t idx = -1;
    uint8_t s[1100];
    int sl = 0, open = 0;
    while (pos + 8 <= size) {
        int32_t seq = (int32_t)rd32(data + pos), ln = (int32_t)rd32(data + pos + 4);
        if (ln < 0 || pos + 8 + (size_t)ln > size) break;
        breader_t rd = {pad + pos + 8, (size_t)ln * 8, 0};
        P2->seq = seq;
        msg_begin();
        g_packing = 1;
        g_rd = &rd;
        g_nj = 0;
        g_journal = 1;
        int ok = try_parse2();
        if (!ok) rollback();
        g_journal = 0;
        g_packing = 0;
        pos += 8 + ln;
        if (!ok) continue;
        for (size_t i = 0; i < g_nrec; i++) {
            rec_t *r = &g_recs[i];
            if (r->kind == K_STRBEGIN && r->ctx == c_str) {
                if (open) scan_string(s, sl, idx);
                idx++;
                sl = 0;
                open = 1;
            } else if (r->kind == K_TEXT && r->ctx == c_str && r->v && sl < (int)sizeof s) {
                s[sl++] = (uint8_t)r->v;
            }
        }
        if (open) scan_string(s, sl, idx);
        open = 0;
    }
    free(pad);
    memset(P2, 0, sizeof *P2);
}

/* encoder: AC stream into AC.out, text/raw bytes into g_bout */
static void pack2_body(const uint8_t *data, size_t size, stats_t *st) {
    memset(st, 0, sizeof *st);
    uint8_t *pad = xmalloc(size + 16);
    memcpy(pad, data, size);
    memset(pad + size, 0, 16);
    size_t pos = 0;
    int32_t prev_seq = 0;
    g_bout.n = 0;
    ac_start_enc();
    while (pos + 8 <= size) {
        int32_t seq = (int32_t)rd32(data + pos), ln = (int32_t)rd32(data + pos + 4);
        if (ln < 0 || pos + 8 + (size_t)ln > size) break;
        breader_t rd = {pad + pos + 8, (size_t)ln * 8, 0};
        P2->seq = seq;
        msg_begin();
        g_packing = 1;
        g_rd = &rd;
        g_nj = 0;
        g_journal = 1;
        int ok = try_parse2();
        if (!ok) rollback();
        g_journal = 0;
        g_packing = 0;
        acval(M_KIND, 8, ok ? 0 : 1, -1, 0);
        acpred(M_SEQ, 32, (uint32_t)seq, (uint32_t)prev_seq + 1, -1, 0);
        prev_seq = seq;
        if (!ok) {
            acval(M_RAWLEN, 32, (uint32_t)ln, -1, 0);
            buf_add(&g_bout, data + pos + 8, ln);
            st->raw++;
            pos += 8 + ln;
            continue;
        }
        for (size_t i = 0; i < g_nrec; i++) m2_p1(i);
        m2_p2();
        size_t tail = rd.n - rd.pos;
        st->parsed++;
        st->tail_bytes += (long)(tail / 8);
        acval(M_TAILN, 32, (uint32_t)tail, -1, 0);
        while (tail > 0) {
            int k = tail < 24 ? (int)tail : 24;
            acval(M_TAIL, k, br_raw(&rd, k), -1, 0);
            tail -= k;
        }
        pos += 8 + ln;
    }
    acval(M_KIND, 8, 2, -1, 0);
    buf_add(&g_bout, data + pos, size - pos);
    ac_flush();
    free(pad);
}

static void unpack2_body(buf_t *out, uint64_t size) {
    int32_t prev_seq = 0;
    bwriter_t *w = &g_uw;
    for (;;) {
        uint32_t kind = acval(M_KIND, 8, 0, -1, 0);
        if (kind == 2) break;
        if (kind > 1) fail("bad message kind");
        int32_t seq = (int32_t)acpred(M_SEQ, 32, 0, (uint32_t)prev_seq + 1, -1, 0);
        prev_seq = seq;
        if (kind == 1) {
            uint32_t n = acval(M_RAWLEN, 32, 0, -1, 0);
            if (g_bpos + n > g_nbytes) fail("byte stream exhausted");
            buf_u32(out, (uint32_t)seq);
            buf_u32(out, n);
            buf_add(out, g_bytes + g_bpos, n);
            g_bpos += n;
        } else {
            P2->seq = seq;
            msg_begin();
            parse_message2();
            m2_p2();
            w->out.n = 0;
            w->acc = 0;
            w->nacc = 0;
            for (size_t i = 0; i < g_nrec; i++)
                if (g_recs[i].n) bw_write(w, g_recs[i].n, g_recs[i].v);
            uint32_t tail = acval(M_TAILN, 32, 0, -1, 0);
            if (tail > (1u << 27)) fail("bad tail");
            while (tail > 0) {
                int k = tail < 24 ? (int)tail : 24;
                bw_raw(w, acval(M_TAIL, k, 0, -1, 0), k);
                tail -= k;
            }
            if (w->nacc) fail("unaligned message end");
            buf_u32(out, (uint32_t)seq);
            buf_u32(out, (uint32_t)w->out.n);
            buf_add(out, w->out.p, w->out.n);
        }
        if (out->n > size) fail("output larger than recorded size");
    }
    buf_add(out, g_bytes + g_bpos, g_nbytes - g_bpos);
}

static int try_unpack2(buf_t *out, uint64_t size) {
    if (setjmp(fail_jmp)) return 0;
    unpack2_body(out, size);
    return 1;
}

static uint8_t MODEL2_FP[8];
static void init_fp2(void) {
    char s[160];
    uint8_t h[32];
    snprintf(s, sizeof s, "dmz-model-%d:%s", MODEL2_VERSION, TABLES_SHA);
    sha256(s, strlen(s), h);
    memcpy(MODEL2_FP, h, 8);
}

/* container mode 2: header | model fp | u8 key count | 32-byte keys | u32 AC length | AC stream |
   LZMA(text and raw bytes) */
static void encode_container2(buf_t *out, const uint8_t *data, size_t size, stats_t *st) {
    v2_begin();
    prescan_keys(data, size);
    pack2_body(data, size, st);
    v2_end();
    uint8_t h[32];
    sha256(data, size, h);
    out->n = 0;
    buf_add(out, MAGIC, 4);
    buf_byte(out, 2);
    buf_u64(out, size);
    buf_add(out, h, 32);
    buf_add(out, MODEL2_FP, 8);
    buf_byte(out, (uint8_t)g_nkeys);
    for (int k = 0; k < g_nkeys; k++) buf_add(out, g_keys[k], 32);
    buf_u32(out, (uint32_t)AC.out.n);
    buf_add(out, AC.out.p, AC.out.n);
    lz_encode(out, g_bout.p, g_bout.n, 3, 2);
}

static int decode_body2(const uint8_t *blob, size_t len, uint64_t size, buf_t *out, const char **err) {
    size_t pos = 45;
    if (len < pos + 12) { *err = "truncated"; return -1; }
    if (memcmp(blob + pos, MODEL2_FP, 8)) { *err = "packed with a different model version"; return -1; }
    pos += 8;
    g_nkeys = blob[pos++];
    if (g_nkeys > MAXKEYS || len < pos + 32 * (size_t)g_nkeys + 4) { *err = "truncated"; return -1; }
    for (int k = 0; k < g_nkeys; k++) memcpy(g_keys[k], blob + pos + 32 * k, 32);
    pos += 32 * (size_t)g_nkeys;
    uint32_t acn = rd32(blob + pos);
    pos += 4;
    if (pos + acn > len) { *err = "truncated"; return -1; }
    buf_t bytes = {0};
    if (lz_decode(&bytes, blob + pos + acn, len - pos - acn)) { *err = "corrupt data"; return -1; }
    v2_begin();
    ac_start_dec(blob + pos, acn);
    g_bytes = bytes.p;
    g_nbytes = bytes.n;
    g_bpos = 0;
    g_packing = 0;
    g_journal = 0;
    fail_why = NULL;
    int ok = try_unpack2(out, size);
    v2_end();
    free(bytes.p);
    g_bytes = NULL;
    if (!ok) { *err = fail_why ? fail_why : "decode failed"; return -1; }
    return 0;
}
