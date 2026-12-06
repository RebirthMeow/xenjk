/*
 * dmpack: lossless repacker for Jedi Academy dm_26 demos.
 *
 * FROZEN (2026-12-05). The reference implementation is now the Rust port in dmpack-rs/.
 * This C version stays as history: it writes and reads v2 model 3, the format it shares
 * byte for byte with the Rust port. New model versions and fixes go into the Rust port
 * only. It lacks the Rust port's checks on damaged archives (bounded memory and time,
 * strict stream endings), so use the Rust port to unpack files of unknown condition.
 *
 *   dmpack pack   [--v1] [--fast] in.dm_26 out.dmz
 *   dmpack unpack in.dmz   out.dm_26
 *   dmpack test   [--v1] [--fast] [--xz] demo.dm_26 ...   (round trip in memory + size table)
 *
 * Packing writes format v2 (container mode 2, see dmz2.h): every parsed value is
 * arithmetic coded under mixed context models, with physics and copy predictors
 * for players, and base_enhanced's encrypted spec info (encs/encb) stored as plaintext
 * and re-encrypted on unpack when the demo carries the round's key (enck, sent at
 * intermission). About half the size of v1. If the v2 file does not round-trip
 * exactly, the packer falls back to v1, then to raw LZMA. Unpacking reads every
 * mode. --v1 writes v1 directly. --fast uses LZMA preset 9 instead of 9e for the
 * LZMA parts (all of v1; the text block of v2): faster, slightly larger.
 *
 * v1 (modes 0 and 1) is the format dmpack.py also reads and writes; see that
 * file for how it works. In short: every MSG_ReadBits call of the client parser is
 * recorded under a context, stored as a (predicted) value in per-context byte
 * planes, and the planes go through one LZMA2 block. The unpacker runs the same
 * parser on the stored values and re-emits the bits, so the file comes back
 * byte for byte. Unparseable messages are stored raw; the packer verifies its
 * own output and falls back to plain LZMA if anything differs; the header holds
 * a SHA-256 of the original and a fingerprint of the model.
 *
 * Build (MSYS2 mingw64 gcc, static liblzma):
 *   gcc -O2 -ffp-contract=off -o dmpack.exe dmpack.c -static -llzma
 * -ffp-contract=off matters: predictions must round the same on every machine
 * and as Python's do (no fused multiply-add). v2 uses its own sin/cos for the
 * same reason. Memory for a 22 MB demo: about 220 MB to pack, 160 MB to unpack.
 */
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LZMA_API_STATIC
#include <lzma.h>

#include "dm26_tables.h"

#define MODEL_VERSION 1
#define GENTITYNUM_BITS 10
#define MAX_GENTITIES (1 << GENTITYNUM_BITS)
#define PACKET_MASK 31
#define FLOAT_INT_BITS 13
#define STAT_WEAPONS 4
#define MAX_WEAPONS 19
enum { SVC_NOP = 1, SVC_GAMESTATE, SVC_CONFIGSTRING, SVC_BASELINE, SVC_SERVERCOMMAND,
       SVC_DOWNLOAD, SVC_SNAPSHOT, SVC_SETGAME, SVC_MAPCHANGE, SVC_EOF };

static void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(2);
}

static void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) die("out of memory");
    return p;
}

static void *xcalloc(size_t n) {
    void *p = calloc(1, n ? n : 1);
    if (!p) die("out of memory");
    return p;
}

/* ------------------------------------------------------------------ buffers */

typedef struct { uint8_t *p; size_t n, cap; } buf_t;

static void buf_reserve(buf_t *b, size_t extra) {
    if (b->n + extra <= b->cap) return;
    size_t c = b->cap ? b->cap : 256;
    while (c < b->n + extra) c *= 2;
    b->p = realloc(b->p, c);
    if (!b->p) die("out of memory");
    b->cap = c;
}
static inline void buf_byte(buf_t *b, uint8_t v) {
    if (b->n == b->cap) buf_reserve(b, 1);
    b->p[b->n++] = v;
}
static void buf_add(buf_t *b, const void *p, size_t n) {
    buf_reserve(b, n);
    memcpy(b->p + b->n, p, n);
    b->n += n;
}
static void buf_u32(buf_t *b, uint32_t v) { for (int i = 0; i < 4; i++) buf_byte(b, (uint8_t)(v >> (8 * i))); }
static void buf_u64(buf_t *b, uint64_t v) { for (int i = 0; i < 8; i++) buf_byte(b, (uint8_t)(v >> (8 * i))); }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t rd64(const uint8_t *p) { return rd32(p) | (uint64_t)rd32(p + 4) << 32; }

/* ------------------------------------------------------------------ sha256 */

typedef struct { uint32_t h[8]; uint64_t len; uint8_t blk[64]; size_t n; } sha_t;
static const uint32_t SHA_K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(sha_t *s, const uint8_t *p) {
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + SHA_K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static void sha_init(sha_t *s) {
    static const uint32_t H0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, H0, sizeof H0);
    s->len = 0;
    s->n = 0;
}
static void sha_update(sha_t *s, const void *data, size_t n) {
    const uint8_t *p = data;
    s->len += n;
    while (n) {
        size_t k = 64 - s->n < n ? 64 - s->n : n;
        memcpy(s->blk + s->n, p, k);
        s->n += k; p += k; n -= k;
        if (s->n == 64) { sha_block(s, s->blk); s->n = 0; }
    }
}
static void sha_final(sha_t *s, uint8_t out[32]) {
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80, z = 0, l[8];
    sha_update(s, &pad, 1);
    while (s->n != 56) sha_update(s, &z, 1);
    for (int i = 0; i < 8; i++) l[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_update(s, l, 8);
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 4; j++) out[4 * i + j] = (uint8_t)(s->h[i] >> (24 - 8 * j));
}
static void sha256(const void *p, size_t n, uint8_t out[32]) {
    sha_t s;
    sha_init(&s);
    sha_update(&s, p, n);
    sha_final(&s, out);
}

/* ------------------------------------------------------------------ lzma */

static int g_fast, g_v1;

static void lz_encode(buf_t *out, const uint8_t *p, size_t n, unsigned lc, unsigned pb) {
    lzma_options_lzma opt;
    if (lzma_lzma_preset(&opt, g_fast ? 9 : (9 | LZMA_PRESET_EXTREME))) die("lzma preset");
    uint32_t d = 4096;
    while (d < n && d < (64u << 20)) d <<= 1;
    opt.dict_size = d;
    opt.lc = lc;
    opt.lp = 0;
    opt.pb = pb;
    lzma_filter f[2] = {{LZMA_FILTER_LZMA2, &opt}, {LZMA_VLI_UNKNOWN, NULL}};
    size_t cap = n + n / 8 + 4096, pos = 0;
    buf_reserve(out, cap);
    if (lzma_raw_buffer_encode(f, NULL, p, n, out->p + out->n, &pos, cap) != LZMA_OK) die("lzma encode failed");
    out->n += pos;
}

/* returns 0 on success; decodes the whole input */
static int lz_decode(buf_t *out, const uint8_t *p, size_t n) {
    lzma_options_lzma opt;
    memset(&opt, 0, sizeof opt);
    opt.dict_size = 64u << 20;
    lzma_filter f[2] = {{LZMA_FILTER_LZMA2, &opt}, {LZMA_VLI_UNKNOWN, NULL}};
    lzma_stream s = LZMA_STREAM_INIT;
    if (lzma_raw_decoder(&s, f) != LZMA_OK) return -1;
    s.next_in = p;
    s.avail_in = n;
    for (;;) {
        buf_reserve(out, n * 4 + 65536);
        s.next_out = out->p + out->n;
        s.avail_out = out->cap - out->n;
        lzma_ret r = lzma_code(&s, LZMA_FINISH);
        out->n = out->cap - s.avail_out;
        if (r == LZMA_STREAM_END) break;
        if (r != LZMA_OK && r != LZMA_BUF_ERROR) { lzma_end(&s); return -1; }
        if (r == LZMA_BUF_ERROR && s.avail_out) { lzma_end(&s); return -1; }
        if (!s.avail_in && s.avail_out) break; /* raw LZMA2 ends at its end marker or input end */
    }
    lzma_end(&s);
    return 0;
}

/* ------------------------------------------------------------------ contexts and streams */

#define MAX_CTX 8192
#define PLANES 4
static char *ctx_name[MAX_CTX];
static int nctx;

static int intern(const char *fmt, ...) {
    char tmp[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    for (int i = 0; i < nctx; i++)
        if (!strcmp(ctx_name[i], tmp)) return i;
    if (nctx == MAX_CTX) die("too many contexts");
    ctx_name[nctx] = strdup(tmp);
    return nctx++;
}

static int M_SEQ, M_KIND, M_RAWLEN, M_RAW, M_TAILN, M_TAIL, M_TRAILER;
static int m_ack, m_cmd, m_game, c_seq, c_str, g_cseq, g_cmd, g_csi, g_cs, g_bnum, g_client, g_feed, g_rmg;
static int s_time, s_delta, s_flags, s_alen, s_area, s_num, e_rm, e_nd, e_lc, p_pilot;
static int e_c[ENT_COUNT][2], e_z[ENT_COUNT], e_f[ENT_COUNT], e_t[ENT_COUNT], e_F[ENT_COUNT], e_v[ENT_COUNT];
#define MAXPS 160
typedef struct {
    int lc, c[MAXPS][2], f[MAXPS], t[MAXPS], F[MAXPS], v[MAXPS], arr;
    int grp[4], grpm[4], grpi[4][16]; /* st, pe, am, pw */
} pstag_t;
static pstag_t TAG[3]; /* p (normal), q (pilot), v (vehicle) */

static void init_contexts(void) {
    M_SEQ = intern("M.seq"); M_KIND = intern("M.kind"); M_RAWLEN = intern("M.rawlen"); M_RAW = intern("M.raw");
    M_TAILN = intern("M.tailn"); M_TAIL = intern("M.tail"); M_TRAILER = intern("M.trailer");
    m_ack = intern("m.ack"); m_cmd = intern("m.cmd"); m_game = intern("m.game");
    c_seq = intern("c.seq"); c_str = intern("c.str");
    g_cseq = intern("g.cseq"); g_cmd = intern("g.cmd"); g_csi = intern("g.csi"); g_cs = intern("g.cs");
    g_bnum = intern("g.bnum"); g_client = intern("g.client"); g_feed = intern("g.feed"); g_rmg = intern("g.rmg");
    s_time = intern("s.time"); s_delta = intern("s.delta"); s_flags = intern("s.flags"); s_alen = intern("s.alen");
    s_area = intern("s.area"); s_num = intern("s.num");
    e_rm = intern("e.rm"); e_nd = intern("e.nd"); e_lc = intern("e.lc"); p_pilot = intern("p.pilot");
    for (int i = 0; i < ENT_COUNT; i++) {
        e_c[i][0] = intern("e.c%d.0", i); e_c[i][1] = intern("e.c%d.1", i);
        e_z[i] = intern("e.z%d", i); e_f[i] = intern("e.f%d", i); e_t[i] = intern("e.t%d", i);
        e_F[i] = intern("e.F%d", i); e_v[i] = intern("e.v%d", i);
    }
    static const char tags[3] = {'p', 'q', 'v'};
    static const char *grp[4] = {"st", "pe", "am", "pw"};
    const int counts[3] = {PLAYER_COUNT, PILOT_COUNT, VEHICLE_COUNT};
    for (int t = 0; t < 3; t++) {
        pstag_t *T = &TAG[t];
        char c = tags[t];
        T->lc = intern("%c.lc", c);
        for (int i = 0; i < counts[t]; i++) {
            T->c[i][0] = intern("%c.c%d.0", c, i); T->c[i][1] = intern("%c.c%d.1", c, i);
            T->f[i] = intern("%c.f%d", c, i); T->t[i] = intern("%c.t%d", c, i);
            T->F[i] = intern("%c.F%d", c, i); T->v[i] = intern("%c.v%d", c, i);
        }
        T->arr = intern("%c.arr", c);
        for (int g = 0; g < 4; g++) {
            T->grp[g] = intern("%c.%s", c, grp[g]);
            T->grpm[g] = intern("%c.%sm", c, grp[g]);
            for (int i = 0; i < 16; i++) T->grpi[g][i] = intern("%c.%s%d", c, grp[g], i);
        }
    }
}

typedef struct {
    buf_t s[MAX_CTX][PLANES];
    size_t cur[MAX_CTX][PLANES];
    uint8_t present[MAX_CTX][PLANES];
} streams_t;

static void streams_free(streams_t *S) {
    for (int i = 0; i < MAX_CTX; i++)
        for (int b = 0; b < PLANES; b++) free(S->s[i][b].p);
    free(S);
}

static inline void s_put(streams_t *S, int ctx, int n, uint32_t v) {
    int w = (n + 7) >> 3;
    for (int b = 0; b < w; b++) {
        buf_byte(&S->s[ctx][b], (uint8_t)(v >> (8 * b)));
        S->present[ctx][b] = 1;
    }
}

/* ------------------------------------------------------------------ failure */

static jmp_buf fail_jmp;
static const char *fail_why;
static void fail(const char *why) {
    fail_why = why;
    longjmp(fail_jmp, 1);
}

static inline uint32_t s_get(streams_t *S, int ctx, int n) {
    int w = (n + 7) >> 3;
    uint32_t v = 0;
    for (int b = 0; b < w; b++) {
        size_t c = S->cur[ctx][b];
        if (c >= S->s[ctx][b].n) fail("stream exhausted");
        v |= (uint32_t)S->s[ctx][b].p[c] << (8 * b);
        S->cur[ctx][b] = c + 1;
    }
    /* a valid file never has bits above n; masking keeps a damaged one from
       steering array indexes before the hash check rejects it */
    return v & (n >= 32 ? 0xFFFFFFFFu : (1u << n) - 1);
}

/* ------------------------------------------------------------------ bits */

static uint32_t HUFF_DEC[2048]; /* sym | len << 16, or ~0 */

static void init_huff(void) {
    memset(HUFF_DEC, 0xFF, sizeof HUFF_DEC);
    for (int s = 0; s < 256; s++)
        for (unsigned hi = 0; hi < (1u << (11 - HUFF_LEN[s])); hi++)
            HUFF_DEC[HUFF_VAL[s] | hi << HUFF_LEN[s]] = s | (uint32_t)HUFF_LEN[s] << 16;
}

typedef struct { const uint8_t *d; size_t n, pos; } breader_t; /* d padded by 8 bytes */

static inline uint64_t load64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

static inline uint32_t br_raw(breader_t *r, int k) {
    size_t p = r->pos;
    if (p + k > r->n) fail("overrun");
    r->pos = p + k;
    return (uint32_t)((load64(r->d + (p >> 3)) >> (p & 7)) & ((1ull << k) - 1));
}

static inline uint32_t br_read(breader_t *r, int nbits) {
    int nb = nbits & 7;
    uint32_t v = nb ? br_raw(r, nb) : 0;
    for (int i = 0; i < (nbits - nb) >> 3; i++) {
        size_t p = r->pos;
        uint32_t e = HUFF_DEC[(load64(r->d + (p >> 3)) >> (p & 7)) & 0x7FF];
        if (e == 0xFFFFFFFFu || p + (e >> 16) > r->n) fail("bad huffman code");
        r->pos = p + (e >> 16);
        v |= (e & 0xFF) << (nb + 8 * i);
    }
    return v;
}

typedef struct { buf_t out; uint64_t acc; int nacc; } bwriter_t;

static inline void bw_raw(bwriter_t *w, uint32_t v, int k) {
    w->acc |= (uint64_t)v << w->nacc;
    w->nacc += k;
    while (w->nacc >= 8) {
        buf_byte(&w->out, (uint8_t)w->acc);
        w->acc >>= 8;
        w->nacc -= 8;
    }
}

static inline void bw_write(bwriter_t *w, int nbits, uint32_t v) {
    int nb = nbits & 7;
    if (nb) {
        bw_raw(w, v & ((1u << nb) - 1), nb);
        v >>= nb;
    }
    for (int i = 0; i < (nbits - nb) >> 3; i++) {
        bw_raw(w, HUFF_VAL[v & 255], HUFF_LEN[v & 255]);
        v >>= 8;
    }
}

/* ------------------------------------------------------------------ value coding */

static inline uint32_t maskn(int n) { return n >= 32 ? 0xFFFFFFFFu : (1u << n) - 1; }
static inline uint32_t zig(uint32_t d, int n) {
    uint64_t m = (uint64_t)maskn(n);
    if (d >> (n - 1)) return (uint32_t)(((((m + 1) - d) << 1) - 1) & m);
    return (uint32_t)(((uint64_t)d << 1) & m);
}
static inline uint32_t unzig(uint32_t z, int n) {
    uint64_t m = maskn(n);
    if (z & 1) return (uint32_t)((uint64_t)(-(int64_t)(((uint64_t)z + 1) >> 1)) & m);
    return (z >> 1) & (uint32_t)m;
}
static inline uint32_t ford(uint32_t v) { return (v & 0x80000000u) ? ~v : (v | 0x80000000u); }
static inline uint32_t funord(uint32_t o) { return (o & 0x80000000u) ? (o & 0x7FFFFFFFu) : ~o; }
static inline float f32(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static inline uint32_t fbits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }

typedef struct { uint16_t ctx; uint8_t n; uint32_t v; } pend_t;

static int g_packing;          /* 1: values come from bits; 0: from streams */
static breader_t *g_rd;
static bwriter_t *g_wr;
static streams_t *g_S;
static pend_t *g_pend;
static size_t g_npend, g_cappend;

static inline void pend(int ctx, int n, uint32_t v) {
    if (g_npend == g_cappend) {
        g_cappend = g_cappend ? g_cappend * 2 : 65536;
        g_pend = realloc(g_pend, g_cappend * sizeof *g_pend);
        if (!g_pend) die("out of memory");
    }
    g_pend[g_npend++] = (pend_t){(uint16_t)ctx, (uint8_t)n, v};
}

/* R(n, ctx): one MSG_ReadBits; with a prediction the stream holds the zigzag difference */
static inline uint32_t R(int n, int ctx) {
    if (g_packing) {
        uint32_t v = br_read(g_rd, n);
        pend(ctx, n, v);
        return v;
    }
    uint32_t v = s_get(g_S, ctx, n);
    bw_write(g_wr, n, v);
    return v;
}
static inline uint32_t Rpred(int n, int ctx, uint32_t pred) {
    uint32_t m = maskn(n);
    if (g_packing) {
        uint32_t v = br_read(g_rd, n);
        pend(ctx, n, zig((v - pred) & m, n));
        return v;
    }
    uint32_t v = (unzig(s_get(g_S, ctx, n), n) + pred) & m;
    bw_write(g_wr, n, v);
    return v;
}
/* 32-bit float bits, difference taken in float order */
static inline uint32_t RF(int ctx, uint32_t pred) {
    if (g_packing) {
        uint32_t v = br_read(g_rd, 32);
        pend(ctx, 32, zig(ford(v) - ford(pred), 32));
        return v;
    }
    uint32_t v = funord(unzig(s_get(g_S, ctx, 32), 32) + ford(pred));
    bw_write(g_wr, 32, v);
    return v;
}

/* ------------------------------------------------------------------ parser state */

typedef struct { uint32_t v; uint32_t has; } slot_t;
typedef struct { int32_t valid; int32_t pad; int64_t messageNum; uint32_t vehnum; uint32_t pad2; } snap_t;

typedef struct {
    uint32_t ef[MAX_GENTITIES][ENT_COUNT]; /* entity float bits */
    slot_t ev[MAX_GENTITIES][ENT_COUNT];   /* entity integer values */
    slot_t et[MAX_GENTITIES][ENT_COUNT];   /* time each entity float was last set */
    uint8_t ec[MAX_GENTITIES][ENT_COUNT];  /* changed flag last time */
    uint8_t pc[2][PS_NAME_COUNT];          /* [ps, vps] */
    uint32_t pf[2][PS_NAME_COUNT];
    slot_t pft[2][PS_NAME_COUNT];
    slot_t pv[2][PS_NAME_COUNT];
    slot_t parr[2][4][16];
    slot_t s_time, m_ack, c_seq, area[256];
    snap_t snaps[PACKET_MASK + 1];
    int64_t snap_msg;
    int64_t seq;
} state_t;

typedef struct { void *p; uint32_t sz; uint8_t old[24]; } jent_t;
static jent_t *g_j;
static size_t g_nj, g_capj;
static int g_journal;
static state_t *ST;

static inline void jsave(void *p, size_t sz) {
    if (!g_journal) return;
    if (g_nj == g_capj) {
        g_capj = g_capj ? g_capj * 2 : 65536;
        g_j = realloc(g_j, g_capj * sizeof *g_j);
        if (!g_j) die("out of memory");
    }
    g_j[g_nj].p = p;
    g_j[g_nj].sz = (uint32_t)sz;
    memcpy(g_j[g_nj].old, p, sz);
    g_nj++;
}
#define SET(lv, val) do { jsave(&(lv), sizeof(lv)); (lv) = (val); } while (0)
static void rollback(void) {
    while (g_nj) {
        g_nj--;
        memcpy(g_j[g_nj].p, g_j[g_nj].old, g_j[g_nj].sz);
    }
}

static inline uint32_t Rp(int n, int ctx, slot_t *s) {
    uint32_t v = Rpred(n, ctx, s->v);
    SET(*s, ((slot_t){v, 1}));
    return v;
}

/* ------------------------------------------------------------------ message parser */

static void read_string(int ctx, int limit, int big) {
    int n = 0;
    for (;;) {
        if (R(8, ctx) == 0) break;
        n++;
        if (big ? n >= limit - 1 : n > limit - 1) break;
    }
}

static uint32_t trunc_pred(uint32_t bits) {
    double x = f32(bits);
    if (x == x && fabs(x) < 4096 && x == (double)(int64_t)x) return (uint32_t)((int64_t)x + 4096);
    return 4096;
}

static uint32_t float_pred(uint32_t base, const uint32_t *vslot, const slot_t *tslot, int now_has, uint32_t now) {
    if (!vslot || !now_has) return base;
    float vel = f32(*vslot);
    int64_t dt = (int64_t)now - (int64_t)(tslot->has ? tslot->v : now);
    if (vel == 0.0f || dt == 0 || vel != vel || dt < 0 || dt > 1000) return base;
    volatile double x = (double)f32(base) + (double)vel * (double)dt / 1000.0;
    float y = (float)x;
    if (isinf(y) && !isinf(x)) return base;
    return fbits(y);
}

static uint32_t read_float(int fctx, int tctx, int Fctx, uint32_t *slot, const uint32_t *vslot,
                           slot_t *tslot, int now_has, uint32_t now) {
    uint32_t v;
    if (R(1, fctx) == 0) { /* integral float */
        uint32_t tr = Rpred(FLOAT_INT_BITS, tctx, trunc_pred(*slot));
        v = fbits((float)((int)tr - 4096));
    } else {
        v = RF(Fctx, float_pred(*slot, vslot, tslot, now_has, now));
    }
    SET(*slot, v);
    if (now_has) SET(*tslot, ((slot_t){now, 1}));
    return v;
}

static void read_delta_entity(int num) {
    if (R(1, e_rm)) return;
    if (!R(1, e_nd)) return;
    uint32_t lc = R(8, e_lc);
    if (lc > ENT_COUNT) fail("entity lc");
    state_t *S = ST;
    for (uint32_t i = 0; i < lc; i++) {
        int bits = ENT_BITS[i];
        uint8_t ch = (uint8_t)R(1, e_c[i][S->ec[num][i]]);
        SET(S->ec[num][i], ch);
        if (!ch) continue;
        if (bits == 0) {
            if (!R(1, e_z[i])) {
                SET(S->ef[num][i], 0u);
                continue;
            }
            int vi = ENT_EXTRAP[i];
            read_float(e_f[i], e_t[i], e_F[i], &S->ef[num][i], vi >= 0 ? &S->ef[num][vi] : NULL,
                       &S->et[num][i], (int)S->ev[num][0].has, S->ev[num][0].v);
        } else if (R(1, e_z[i])) {
            Rp(abs(bits), e_v[i], &S->ev[num][i]);
        }
    }
}

/* returns the new m_iVehicleNum */
static uint32_t read_delta_ps(int vehicle, uint32_t from_veh) {
    int t;
    if (vehicle) t = 2;
    else t = R(1, p_pilot) ? 1 : 0;
    const int *bitsA = t == 0 ? PLAYER_BITS : t == 1 ? PILOT_BITS : VEHICLE_BITS;
    const int *nameA = t == 0 ? PLAYER_NAME : t == 1 ? PILOT_NAME : VEHICLE_NAME;
    int count = t == 0 ? PLAYER_COUNT : t == 1 ? PILOT_COUNT : VEHICLE_COUNT;
    pstag_t *T = &TAG[t];
    int sl = vehicle ? 1 : 0;
    state_t *S = ST;
    uint32_t veh = from_veh;
    uint32_t lc = R(8, T->lc);
    if ((int)lc > count) fail("ps lc");
    for (uint32_t i = 0; i < lc; i++) {
        int name = nameA[i], bits = bitsA[i];
        uint8_t ch = (uint8_t)R(1, T->c[i][S->pc[sl][name]]);
        SET(S->pc[sl][name], ch);
        if (!ch) continue;
        uint32_t v;
        if (bits == 0) {
            int ext = PS_EXTRAP[name];
            v = read_float(T->f[i], T->t[i], T->F[i], &S->pf[sl][name], ext >= 0 ? &S->pf[sl][ext] : NULL,
                           &S->pft[sl][name], (int)S->pv[sl][PS_COMMANDTIME].has, S->pv[sl][PS_COMMANDTIME].v);
        } else {
            v = Rp(abs(bits), T->v[i], &S->pv[sl][name]);
        }
        if (name == PS_VEHICLENUM) veh = v;
    }
    if (R(1, T->arr)) {
        static const int width[4] = {16, 16, 16, 32};
        for (int g = 0; g < 4; g++) {
            if (!R(1, T->grp[g])) continue;
            uint32_t mask = R(16, T->grpm[g]);
            for (int i = 0; i < 16; i++)
                if (mask >> i & 1) {
                    int w = (g == 0 && i == STAT_WEAPONS) ? MAX_WEAPONS : width[g];
                    Rp(w, T->grpi[g][i], &S->parr[sl][g][i]);
                }
        }
    }
    return veh;
}

static void parse_snapshot(void) {
    state_t *S = ST;
    Rp(32, s_time, &S->s_time);
    uint32_t dn = R(8, s_delta);
    R(8, s_flags);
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
    uint32_t alen = R(8, s_alen);
    for (uint32_t i = 0; i < alen; i++) Rp(8, s_area, &S->area[i]);
    uint32_t veh = read_delta_ps(0, old ? old->vehnum : 0);
    if (veh) read_delta_ps(1, 0);
    uint32_t prev = 0;
    for (;;) {
        uint32_t num = Rpred(GENTITYNUM_BITS, s_num, prev);
        if (num == MAX_GENTITIES - 1) break;
        prev = num;
        read_delta_entity((int)num);
    }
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

static void parse_gamestate(void) {
    state_t *S = ST;
    for (int i = 0; i <= PACKET_MASK; i++) SET(S->snaps[i], ((snap_t){0, 0, 0, 0, 0}));
    SET(S->snap_msg, (int64_t)0);
    Rp(32, g_cseq, &S->c_seq);
    uint32_t prev = 0xFFFFFFFFu;
    for (;;) {
        uint32_t cmd = R(8, g_cmd);
        if (cmd == SVC_EOF) break;
        if (cmd == SVC_CONFIGSTRING) {
            prev = Rpred(16, g_csi, (prev + 1) & 0xFFFF);
            read_string(g_cs, 8192, 1);
        } else if (cmd == SVC_BASELINE) {
            read_delta_entity((int)R(GENTITYNUM_BITS, g_bnum));
        } else {
            fail("bad gamestate command");
        }
    }
    R(32, g_client);
    R(32, g_feed);
    R(16, g_rmg);
}

static void parse_message(void) {
    state_t *S = ST;
    Rp(32, m_ack, &S->m_ack);
    for (;;) {
        uint32_t cmd = R(8, m_cmd);
        if (cmd == SVC_EOF) return;
        switch (cmd) {
        case SVC_NOP:
        case SVC_MAPCHANGE:
            break;
        case SVC_SERVERCOMMAND:
            Rp(32, c_seq, &S->c_seq);
            read_string(c_str, 1024, 0);
            break;
        case SVC_SNAPSHOT:
            parse_snapshot();
            break;
        case SVC_GAMESTATE:
            parse_gamestate();
            break;
        case SVC_SETGAME:
            for (int i = 0; i < 64; i++)
                if (R(8, m_game) == 0) break;
            break;
        default:
            fail("unsupported command");
        }
    }
}

/* ------------------------------------------------------------------ pack / unpack streams */

typedef struct { int parsed, raw; long tail_bytes; } stats_t;

/* runs parse_message; returns 0 if it called fail(). The setjmp lives here so no
   caller locals are live across the longjmp. */
static int try_parse(void) {
    if (setjmp(fail_jmp)) return 0;
    parse_message();
    return 1;
}

static streams_t *pack_streams(const uint8_t *data, size_t size, stats_t *st) {
    streams_t *S = xcalloc(sizeof *S);
    ST = xcalloc(sizeof *ST);
    memset(st, 0, sizeof *st);
    size_t pos = 0;
    int32_t prev_seq = 0;
    uint8_t *pad = xmalloc(size + 16);
    memcpy(pad, data, size);
    memset(pad + size, 0, 16);
    while (pos + 8 <= size) {
        int32_t seq = (int32_t)rd32(data + pos), ln = (int32_t)rd32(data + pos + 4);
        if (ln < 0 || pos + 8 + (size_t)ln > size) break;
        const uint8_t *payload = data + pos + 8;
        s_put(S, M_SEQ, 32, (uint32_t)((int64_t)seq - prev_seq - 1));
        prev_seq = seq;
        ST->seq = seq;
        breader_t rd = {pad + pos + 8, (size_t)ln * 8, 0};
        g_packing = 1;
        g_rd = &rd;
        g_npend = 0;
        g_nj = 0;
        g_journal = 1;
        if (!try_parse()) {
            rollback();
            g_journal = 0;
            s_put(S, M_KIND, 8, 1);
            s_put(S, M_RAWLEN, 32, (uint32_t)ln);
            buf_add(&S->s[M_RAW][0], payload, ln);
            S->present[M_RAW][0] = 1;
            st->raw++;
            pos += 8 + ln;
            continue;
        }
        g_journal = 0;
        s_put(S, M_KIND, 8, 0);
        for (size_t i = 0; i < g_npend; i++) s_put(S, g_pend[i].ctx, g_pend[i].n, g_pend[i].v);
        size_t tail = rd.n - rd.pos;
        st->parsed++;
        st->tail_bytes += (long)(tail / 8);
        s_put(S, M_TAILN, 32, (uint32_t)tail);
        while (tail > 0) {
            int k = tail < 24 ? (int)tail : 24;
            s_put(S, M_TAIL, k, br_raw(&rd, k));
            tail -= k;
        }
        pos += 8 + ln;
    }
    s_put(S, M_KIND, 8, 2);
    buf_add(&S->s[M_TRAILER][0], data + pos, size - pos);
    S->present[M_TRAILER][0] = 1;
    free(pad);
    free(ST);
    ST = NULL;
    return S;
}

static bwriter_t g_uw;

static void unpack_body(streams_t *S, buf_t *out) {
    int32_t prev_seq = 0;
    for (;;) {
        uint32_t kind = s_get(S, M_KIND, 8);
        if (kind == 2) break;
        int32_t seq = (int32_t)((uint32_t)prev_seq + 1 + s_get(S, M_SEQ, 32));
        prev_seq = seq;
        ST->seq = seq;
        if (kind == 1) {
            uint32_t n = s_get(S, M_RAWLEN, 32);
            buf_t *r = &S->s[M_RAW][0];
            if (S->cur[M_RAW][0] + n > r->n) fail("raw stream exhausted");
            buf_u32(out, (uint32_t)seq);
            buf_u32(out, n);
            buf_add(out, r->p + S->cur[M_RAW][0], n);
            S->cur[M_RAW][0] += n;
            continue;
        }
        bwriter_t *w = &g_uw;
        w->out.n = 0;
        w->acc = 0;
        w->nacc = 0;
        parse_message();
        uint32_t tail = s_get(S, M_TAILN, 32);
        while (tail > 0) {
            int k = tail < 24 ? (int)tail : 24;
            bw_raw(w, s_get(S, M_TAIL, k), k);
            tail -= k;
        }
        if (w->nacc) fail("unaligned message end");
        buf_u32(out, (uint32_t)seq);
        buf_u32(out, (uint32_t)w->out.n);
        buf_add(out, w->out.p, w->out.n);
    }
    buf_add(out, S->s[M_TRAILER][0].p, S->s[M_TRAILER][0].n);
}

static int try_unpack(streams_t *S, buf_t *out) {
    if (setjmp(fail_jmp)) return 0;
    unpack_body(S, out);
    return 1;
}

/* returns 0 on success */
static int unpack_streams(streams_t *S, buf_t *out) {
    ST = xcalloc(sizeof *ST);
    g_packing = 0;
    g_journal = 0;
    g_S = S;
    g_wr = &g_uw;
    fail_why = NULL;
    int ok = try_unpack(S, out);
    free(ST);
    ST = NULL;
    return ok ? 0 : -1;
}

/* ------------------------------------------------------------------ container */

static const uint8_t MAGIC[4] = {'D', 'M', 'Z', '1'};
static uint8_t MODEL_FP[8];

static void init_fp(void) {
    char s[160];
    uint8_t h[32];
    snprintf(s, sizeof s, "dmz-model-%d:%s", MODEL_VERSION, TABLES_SHA);
    sha256(s, strlen(s), h);
    memcpy(MODEL_FP, h, 8);
}

typedef struct { int ctx, plane; char name[72]; } sname_t;
static int cmp_sname(const void *a, const void *b) { return strcmp(((const sname_t *)a)->name, ((const sname_t *)b)->name); }

static void stream_name(char *dst, int ctx, int plane) {
    if (plane) snprintf(dst, 72, "%s#%d", ctx_name[ctx], plane);
    else snprintf(dst, 72, "%s", ctx_name[ctx]);
}

static void encode_container(buf_t *out, streams_t *S, const uint8_t *orig, size_t size) {
    sname_t *list = xmalloc(sizeof *list * MAX_CTX * PLANES);
    int n = 0;
    for (int c = 0; c < nctx; c++)
        for (int b = 0; b < PLANES; b++)
            if (S->present[c][b]) {
                list[n].ctx = c;
                list[n].plane = b;
                stream_name(list[n].name, c, b);
                n++;
            }
    qsort(list, n, sizeof *list, cmp_sname);
    buf_t toc = {0}, body = {0}, tocc = {0};
    for (int i = 0; i < n; i++) {
        size_t nl = strlen(list[i].name);
        buf_byte(&toc, (uint8_t)nl);
        buf_add(&toc, list[i].name, nl);
        buf_u32(&toc, (uint32_t)S->s[list[i].ctx][list[i].plane].n);
        buf_add(&body, S->s[list[i].ctx][list[i].plane].p, S->s[list[i].ctx][list[i].plane].n);
    }
    lz_encode(&tocc, toc.p, toc.n, 3, 2);
    uint8_t h[32];
    sha256(orig, size, h);
    buf_add(out, MAGIC, 4);
    buf_byte(out, 0);
    buf_u64(out, size);
    buf_add(out, h, 32);
    buf_add(out, MODEL_FP, 8);
    buf_u32(out, (uint32_t)tocc.n);
    buf_u32(out, (uint32_t)n);
    buf_add(out, tocc.p, tocc.n);
    lz_encode(out, body.p, body.n, 0, 0);
    free(toc.p);
    free(body.p);
    free(tocc.p);
    free(list);
}

static int find_stream(const char *name, int *ctx, int *plane) {
    char base[72];
    snprintf(base, sizeof base, "%s", name);
    *plane = 0;
    char *hash = strchr(base, '#');
    if (hash) {
        *plane = atoi(hash + 1);
        *hash = 0;
        if (*plane < 1 || *plane >= PLANES) return -1;
    }
    for (int i = 0; i < nctx; i++)
        if (!strcmp(ctx_name[i], base)) { *ctx = i; return 0; }
    return -1;
}

static int decode_body2(const uint8_t *blob, size_t len, uint64_t size, buf_t *out, const char **err);

/* returns 0 on success; err gets a reason */
static int decode_container(const uint8_t *blob, size_t len, buf_t *out, const char **err) {
    if (len < 45 || memcmp(blob, MAGIC, 4)) { *err = "not a DMZ1 file"; return -1; }
    uint8_t mode = blob[4];
    uint64_t size = rd64(blob + 5);
    const uint8_t *digest = blob + 13;
    size_t pos = 45;
    out->n = 0;
    if (mode == 1) {
        if (lz_decode(out, blob + pos, len - pos)) { *err = "corrupt data"; return -1; }
    } else if (mode == 0) {
        if (len < pos + 16) { *err = "truncated"; return -1; }
        if (memcmp(blob + pos, MODEL_FP, 8)) { *err = "packed with a different model version"; return -1; }
        pos += 8;
        uint32_t tl = rd32(blob + pos), count = rd32(blob + pos + 4);
        pos += 8;
        if (pos + tl > len) { *err = "truncated"; return -1; }
        buf_t toc = {0}, body = {0};
        if (lz_decode(&toc, blob + pos, tl) || lz_decode(&body, blob + pos + tl, len - pos - tl)) {
            *err = "corrupt data";
            free(toc.p); free(body.p);
            return -1;
        }
        streams_t *S = xcalloc(sizeof *S);
        size_t t = 0, b = 0;
        int bad = 0;
        for (uint32_t i = 0; i < count && !bad; i++) {
            if (t >= toc.n) { bad = 1; break; }
            int nl = toc.p[t];
            char name[72];
            if (t + 1 + nl + 4 > toc.n || nl >= 72) { bad = 1; break; }
            memcpy(name, toc.p + t + 1, nl);
            name[nl] = 0;
            uint32_t ln = rd32(toc.p + t + 1 + nl);
            t += 5 + nl;
            int c, p;
            if (find_stream(name, &c, &p) || b + ln > body.n) { bad = 1; break; }
            buf_add(&S->s[c][p], body.p + b, ln);
            S->present[c][p] = 1;
            b += ln;
        }
        if (bad || b != body.n) {
            *err = "stream table does not match the body";
            streams_free(S); free(toc.p); free(body.p);
            return -1;
        }
        free(toc.p);
        free(body.p);
        int rc = unpack_streams(S, out);
        streams_free(S);
        if (rc) { *err = fail_why ? fail_why : "parse failed"; return -1; }
    } else if (mode == 2) {
        if (decode_body2(blob, len, size, out, err)) return -1;
    } else {
        *err = "unknown mode";
        return -1;
    }
    uint8_t h[32];
    sha256(out->p, out->n, h);
    if (out->n != size || memcmp(h, digest, 32)) { *err = "unpacked data does not match the stored hash"; return -1; }
    return 0;
}

#include "dmz2.h"

/* pack with self-check: v2 (arithmetic coded), else v1 streams, else raw LZMA,
   whichever first round-trips exactly */
static int self_check(const buf_t *out, const uint8_t *data, size_t size, const char **err) {
    buf_t chk = {0};
    *err = NULL;
    int ok = decode_container(out->p, out->n, &chk, err) == 0 && chk.n == size && !memcmp(chk.p, data, size);
    free(chk.p);
    return ok;
}

static void pack(buf_t *out, const uint8_t *data, size_t size, stats_t *st, const char **mode) {
    const char *err = NULL;
    int ok;
    if (!g_v1) {
        encode_container2(out, data, size, st);
        ok = self_check(out, data, size, &err);
#ifdef DMPACK_FORCE_V1 /* test build: exercise the v1 fallback */
        ok = 0;
#endif
        if (ok) {
            *mode = "v2";
            return;
        }
        fprintf(stderr, "v2 round trip failed (%s); trying v1 streams\n", err ? err : "mismatch");
    }
    streams_t *S = pack_streams(data, size, st);
    out->n = 0;
    encode_container(out, S, data, size);
    streams_free(S);
    ok = self_check(out, data, size, &err);
#ifdef DMPACK_FORCE_RAW /* test build: exercise the whole-file fallback */
    ok = 0;
#endif
    if (ok) {
        *mode = "streams";
        return;
    }
    fprintf(stderr, "structured round trip failed (%s); storing raw\n", err ? err : "mismatch");
    uint8_t h[32];
    sha256(data, size, h);
    out->n = 0;
    buf_add(out, MAGIC, 4);
    buf_byte(out, 1);
    buf_u64(out, size);
    buf_add(out, h, 32);
    lz_encode(out, data, size, 3, 2);
    *mode = "raw";
}

/* ------------------------------------------------------------------ cli */

static uint8_t *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open %s", path);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = xmalloc((size_t)sz + 1);
    if (sz && fread(p, 1, (size_t)sz, f) != (size_t)sz) die("cannot read %s", path);
    fclose(f);
    *n = (size_t)sz;
    return p;
}

static void write_file(const char *path, const uint8_t *p, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) die("cannot create %s", path);
    if (n && fwrite(p, 1, n, f) != n) die("cannot write %s", path);
    if (fclose(f)) die("cannot write %s", path);
}

static double now_s(void) { return (double)clock() / CLOCKS_PER_SEC; }

int main(int argc, char **argv) {
    init_huff();
    init_contexts();
    init_fp();
    init_v2_contexts();
    init_fp2();
    /* drop --fast wherever it appears */
    int j = 1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--fast")) g_fast = 1;
        else if (!strcmp(argv[i], "--v1")) g_v1 = 1;
        else argv[j++] = argv[i];
    }
    argc = j;
    if (argc == 4 && !strcmp(argv[1], "pack")) {
        size_t n;
        uint8_t *d = read_file(argv[2], &n);
        buf_t out = {0};
        stats_t st;
        const char *mode;
        pack(&out, d, n, &st, &mode);
        write_file(argv[3], out.p, out.n);
        printf("%zu -> %zu bytes (%.1f%%) %s, %d parsed, %d raw\n", n, out.n, 100.0 * out.n / (n ? n : 1),
               mode, st.parsed, st.raw);
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "unpack")) {
        size_t n;
        uint8_t *d = read_file(argv[2], &n);
        buf_t out = {0};
        const char *err;
        if (decode_container(d, n, &out, &err)) die("%s: %s", argv[2], err);
        write_file(argv[3], out.p, out.n);
        printf("%zu -> %zu bytes, hash ok\n", n, out.n);
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "test")) {
        int xz = 0, bad = 0;
        double tot[3] = {0, 0, 0};
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--xz")) { xz = 1; continue; }
            size_t n;
            uint8_t *d = read_file(argv[i], &n);
            buf_t out = {0}, back = {0};
            stats_t st;
            const char *mode, *err;
            double t0 = now_s();
            pack(&out, d, n, &st, &mode);
            double t1 = now_s();
            int ok = decode_container(out.p, out.n, &back, &err) == 0 && back.n == n && !memcmp(back.p, d, n);
            double t2 = now_s();
            size_t xzn = 0;
            if (xz) {
                size_t cap = n + n / 2 + 65536, p = 0;
                uint8_t *x = xmalloc(cap);
                if (lzma_easy_buffer_encode(9 | LZMA_PRESET_EXTREME, LZMA_CHECK_CRC64, NULL, d, n, x, &p, cap) == LZMA_OK)
                    xzn = p;
                free(x);
            }
            bad += !ok;
            tot[0] += n; tot[1] += xzn; tot[2] += out.n;
            const char *base = strrchr(argv[i], '/');
            const char *base2 = strrchr(argv[i], '\\');
            if (base2 > base) base = base2;
            base = base ? base + 1 : argv[i];
            printf("%s %10zu ", ok ? "OK " : "BAD", n);
            if (xz) printf("xz %9zu ", xzn);
            printf("dmz %9zu (%5.1f%%", out.n, 100.0 * out.n / (n ? n : 1));
            if (xz && xzn) printf(", %5.1f%% of xz", 100.0 * out.n / xzn);
            printf(") pack %6.2fs unpack %6.2fs %s %d parsed %d raw  %.50s\n", t1 - t0, t2 - t1, mode, st.parsed,
                   st.raw, base);
            fflush(stdout);
            free(d); free(out.p); free(back.p);
        }
        printf("TOTAL %.0f", tot[0]);
        if (xz) printf(" xz %.0f", tot[1]);
        printf(" dmz %.0f (%.1f%%", tot[2], 100 * tot[2] / (tot[0] ? tot[0] : 1));
        if (xz && tot[1]) printf(", %.1f%% of xz", 100 * tot[2] / tot[1]);
        printf("), %d bad\n", bad);
        return bad ? 1 : 0;
    }
    fprintf(stderr, "usage:\n  dmpack pack [--v1] [--fast] in.dm_26 out.dmz\n  dmpack unpack in.dmz out.dm_26\n"
                    "  dmpack test [--v1] [--fast] [--xz] demo.dm_26 ...\n");
    return 2;
}
