/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of xenjk, an OpenJK derivative.

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, see <http://www.gnu.org/licenses/>.
===========================================================================
*/

/*
===========================================================================
BSPZ: a whole map BSP's planes, brush sides and brushes coded by prediction, the rest of the file as it is; each
part a zstd frame. Decoding gives the original file byte for byte (checked against stored hashes), so the map's
checksum and everything keyed on it stay the same. The encoder is tools/levelport/bspz (it includes this header: one
routine codes both ways, so the two cannot drift apart). docs/levelport-bspz.md describes the format.

Per brush: its first side, side count and shader; per side its shader, surface and plane. A plane a side brings is
coded from what the brush already has:
  core sides (a real shader): an exact negation of an earlier core plane (distance from it and the slab thickness),
    a flip or copy of an earlier brush's plane, or a normal (axial, one zero component, general: the large component
    predicted from the others) and a distance through a recent brush's corner;
  bevel sides ("noshader", the compiler's box and edge bevels): predicted from the brush's corners (the core planes'
    triple intersections): box sides from the bounds, edge bevels from an edge crossed with an axis; small residuals.
A box side reusing a plane names nothing when it takes the newest plane of that value, as the compiler does.

Segments: the brushes are cut into segments decoded in parallel. Each owns a range of plane indices; a plane is coded
in the segment that first uses it, and a side using another segment's plane names it (with its value, when the brush's
corners need it).

Floating point: the predictions use only + - * / and sqrt in a fixed order. The file that compiles this must not fuse
multiply-adds (MSVC: no /fp:fast or /fp:contract; GCC/Clang: -ffp-contract=off): a fused result differs in the last
bit and the decode fails its hash check (it does not load a wrong map).
===========================================================================
*/

#ifndef BSPZ_CODEC_H
#define BSPZ_CODEC_H

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include "zstd.h"

#if defined( _MSC_VER )
#pragma fp_contract( off )
#elif defined( __clang__ )
#pragma STDC FP_CONTRACT OFF
#endif

extern "C" unsigned long long ZSTD_XXH64( const void *input, size_t length, unsigned long long seed );

namespace bspz {

static const uint32_t VERSION = 1;
static const uint32_t TAG_META = 0xffff00, TAG_REST = 0xffff01;
static const int HASH_CHUNK_LOG2 = 25;			// the decoded file is hashed in 32 MB chunks (in parallel)

struct Plane { float n[3]; float d; };
struct Side { int32_t plane, shader, surf; };
struct Brush { int32_t first, num, shader; };

#define BSPZ_STREAMS( X ) X( code ) X( negidx ) X( nres_core ) X( nres_edge ) X( cidx ) X( comp1 ) X( comp2 ) X( dist ) \
	X( dres_neg ) X( dres_box ) X( dres_edge ) X( dres_cor ) X( coridx ) X( sref ) X( sshader ) X( ssurf ) X( bfirst ) \
	X( bnum ) X( bshader ) X( twin )
#define BSPZ_ENUM_S( n ) S_##n,
#define BSPZ_NAME_S( n ) #n,
enum { BSPZ_STREAMS( BSPZ_ENUM_S ) S_COUNT };
static const char *const streamNames[S_COUNT] = { BSPZ_STREAMS( BSPZ_NAME_S ) };
static const uint8_t streamTransposed[S_COUNT] = { 0, 0, 0, 0, 0, 0, 0, 1 };	// dist: float bytes regrouped

static inline uint32_t fbits( float f ) { uint32_t u; memcpy( &u, &f, 4 ); return u; }
static inline float bitsf( uint32_t u ) { float f; memcpy( &f, &u, 4 ); return f; }
// floats as ordered integers (-0 below +0), so a residual counts representable steps
static inline int64_t ford( float f ) { uint32_t u = fbits( f ); return ( u & 0x80000000u ) ? -(int64_t)( u & 0x7fffffffu ) - 1 : (int64_t)u; }
static inline float unord( int64_t o ) { return o < 0 ? bitsf( (uint32_t)( -o - 1 ) | 0x80000000u ) : bitsf( (uint32_t)o ); }
static inline bool same( float a, float b ) { return fbits( a ) == fbits( b ); }

// symbols: ENC appends them to its streams; DEC reads them back (a read past a stream's end marks the decode bad)
template <bool ENC> struct Codec {
	std::vector<uint8_t> *w = nullptr;
	const uint8_t *r[S_COUNT] = {};
	size_t rn[S_COUNT] = {}, p[S_COUNT] = {};
	bool bad = false;
	inline unsigned byte( int s ) {
		if ( p[s] >= rn[s] ) { bad = true; return 0; }
		return r[s][p[s]++];
	}
	uint64_t var( int s, uint64_t v = 0 ) {
		if ( ENC ) { std::vector<uint8_t> &b = w[s]; uint64_t x = v; while ( x >= 0x80 ) { b.push_back( (uint8_t)( x | 0x80 ) ); x >>= 7; } b.push_back( (uint8_t)x ); return v; }
		uint64_t x = 0;
		for ( int sh = 0; sh < 64; sh += 7 ) { unsigned c = byte( s ); x |= (uint64_t)( c & 0x7f ) << sh; if ( !( c & 0x80 ) ) return x; }
		bad = true; return 0;
	}
	int64_t zz( int s, int64_t v = 0 ) { uint64_t u = var( s, ( (uint64_t)v << 1 ) ^ (uint64_t)( v >> 63 ) ); return (int64_t)( u >> 1 ) ^ -(int64_t)( u & 1 ); }
	unsigned u8( int s, unsigned v = 0 ) { if ( ENC ) { w[s].push_back( (uint8_t)v ); return v & 0xff; } return byte( s ); }
	uint32_t u32( int s, uint32_t v = 0 ) {
		if ( ENC ) { for ( int i = 0; i < 4; i++ ) w[s].push_back( (uint8_t)( v >> ( 8 * i ) ) ); return v; }
		uint32_t x = 0; for ( int i = 0; i < 4; i++ ) x |= (uint32_t)byte( s ) << ( 8 * i ); return x;
	}
	float f32( int s, float v = 0 ) { return bitsf( u32( s, fbits( v ) ) ); }
};

// ------------------------------------------------------------------ a brush's corners and bevel candidates
static const int CORE_CAP = 24;
struct Corner { double v[3]; unsigned mask; };
struct Cand { float n[3]; int a, b; };

struct Model {
	int nc = 0;
	double pl[CORE_CAP][4];
	std::vector<Corner> cs;
	double mn[3], mx[3];
	bool ok = false, candDone = false;
	static double det3( double a0, double a1, double a2, double b0, double b1, double b2, double c0, double c1, double c2 ) {
		return a0 * ( b1 * c2 - c1 * b2 ) - a1 * ( b0 * c2 - c0 * b2 ) + a2 * ( b0 * c1 - b1 * c0 );
	}
	// the core planes' triple intersections inside all of them, merged within 1e-6
	void build( const Plane *const *core, int n ) {
		ok = false; candDone = false; cs.clear();
		if ( n > CORE_CAP || n < 4 ) return;
		nc = n;
		for ( int i = 0; i < n; i++ ) { pl[i][0] = core[i]->n[0]; pl[i][1] = core[i]->n[1]; pl[i][2] = core[i]->n[2]; pl[i][3] = core[i]->d; }
		for ( int a = 0; a < nc; a++ ) for ( int b = a + 1; b < nc; b++ ) for ( int c = b + 1; c < nc; c++ ) {
			const double *A = pl[a], *B = pl[b], *C = pl[c];
			double dt = det3( A[0], A[1], A[2], B[0], B[1], B[2], C[0], C[1], C[2] );
			if ( fabs( dt ) < 1e-9 ) continue;
			double v[3] = { det3( A[3], A[1], A[2], B[3], B[1], B[2], C[3], C[1], C[2] ) / dt,
							det3( A[0], A[3], A[2], B[0], B[3], B[2], C[0], C[3], C[2] ) / dt,
							det3( A[0], A[1], A[3], B[0], B[1], B[3], C[0], C[1], C[3] ) / dt };
			bool in = true;
			for ( int q = 0; q < nc && in; q++ ) in = v[0] * pl[q][0] + v[1] * pl[q][1] + v[2] * pl[q][2] - pl[q][3] < 0.1;
			if ( !in ) continue;
			unsigned m = ( 1u << a ) | ( 1u << b ) | ( 1u << c );
			bool dup = false;
			for ( auto &k : cs ) if ( fabs( k.v[0] - v[0] ) < 1e-6 && fabs( k.v[1] - v[1] ) < 1e-6 && fabs( k.v[2] - v[2] ) < 1e-6 ) { k.mask |= m; dup = true; break; }
			if ( !dup ) cs.push_back( { { v[0], v[1], v[2] }, m } );
		}
		if ( cs.size() < 4 ) return;
		for ( int k = 0; k < 3; k++ ) { mn[k] = 1e300; mx[k] = -1e300; }
		for ( auto &c : cs ) for ( int k = 0; k < 3; k++ ) { mn[k] = std::min( mn[k], c.v[k] ); mx[k] = std::max( mx[k], c.v[k] ); }
		ok = true;
	}
	struct Edge { int a, b; };
	std::vector<Edge> edges;
	// the edges (corner pairs on two or more common planes, at least 0.5 long); candidate k is edge k / 6 crossed with
	// axis (k % 6) / 2, in direction k % 2
	void candidates() {
		if ( candDone ) return;
		candDone = true;
		edges.clear();
		for ( size_t i = 0; i < cs.size(); i++ ) for ( size_t j = i + 1; j < cs.size(); j++ ) {
			unsigned m = cs[i].mask & cs[j].mask;
			if ( ( m & ( m - 1 ) ) == 0 ) continue;
			double dv[3] = { cs[i].v[0] - cs[j].v[0], cs[i].v[1] - cs[j].v[1], cs[i].v[2] - cs[j].v[2] };
			if ( dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2] < 0.25 ) continue;
			edges.push_back( { (int)i, (int)j } );
		}
	}
	int candCount() const { return (int)edges.size() * 6; }
	bool candAt( int k, Cand &c ) const {
		const Edge &e = edges[k / 6];
		const double *A = cs[e.a].v, *B = cs[e.b].v;
		double dv[3] = { A[0] - B[0], A[1] - B[1], A[2] - B[2] };
		double ln = sqrt( dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2] );
		float f[3] = { (float)( dv[0] / ln ), (float)( dv[1] / ln ), (float)( dv[2] / ln ) };
		int ax = ( k % 6 ) / 2, dir = ( k & 1 ) ? 1 : -1;
		double c0, c1, c2;
		if ( ax == 0 ) { c0 = 0; c1 = f[2] * dir; c2 = -f[1] * dir; }
		else if ( ax == 1 ) { c0 = -f[2] * dir; c1 = 0; c2 = f[0] * dir; }
		else { c0 = f[1] * dir; c1 = -f[0] * dir; c2 = 0; }
		double l2 = sqrt( c0 * c0 + c1 * c1 + c2 * c2 );
		if ( l2 < 0.5 ) return false;
		c.n[0] = (float)( c0 / l2 ) + 0.0f; c.n[1] = (float)( c1 / l2 ) + 0.0f; c.n[2] = (float)( c2 / l2 ) + 0.0f;
		c.a = e.a; c.b = e.b;
		return true;
	}
	// an axial box side's distance: the bound, snapped to the integer within 0.005
	float boxPred( int axis, bool pos ) const {
		float p = pos ? (float)mx[axis] : (float)( -mn[axis] );
		float r = roundf( p ), e = p - r;
		if ( e > -0.005f && e < 0.005f ) p = r;
		return p;
	}
};
static inline float distThrough( const float n[3], const double *v ) {
	return (float)( (double)n[0] * v[0] + (double)n[1] * v[1] + (double)n[2] * v[2] );
}

enum { K_AXIAL, K_NEG, K_ONEZERO, K_GENERAL, K_RAW, K_BOX, K_EDGE, K_TWIN };
static const int NRES_MAX = 64;
static const int DRES_MAX = 1 << 20;
static const int COR_MAX = 4096;        // a core distance through a recent corner, within this many floats
static const int RECENT = 6;            // brushes whose corners predict
static const int MAX_BRUSH_SIDES = 4096;
static const unsigned C_NORMAL = 0x7f;     // the normal's own code follows
static const unsigned C_REFONLY = 0xfe;    // a bevel side reusing a plane named in sref
static const unsigned C_EXPLICIT = 0x80;   // with a value code: its index is named in sref (else implied)

static inline float predComp( float a, float b ) {
	double s = 1.0 - (double)a * a - (double)b * b;
	return (float)sqrt( s > 0 ? s : 0 );
}

struct Stats { long long kinds[8] = {}, negModes[4] = {}, corHits = 0, corTries = 0, implied = 0, twins = 0, copies = 0; };

static inline uint64_t planeHash( const Plane &p ) {
	uint64_t a, b; memcpy( &a, &p, 8 ); memcpy( &b, (const char *)&p + 8, 8 );
	uint64_t h = ( a * 0x9E3779B97F4A7C15ull ) ^ ( b * 0xC2B2AE3D27D4EB4Full );
	return h ^ ( h >> 31 );
}

struct State {
	Plane *P = nullptr; Side *S = nullptr; Brush *B = nullptr;	// ENC: the file's; DEC: written
	int NP = 0, NS = 0, NB = 0, bev = -1; float thick = 8.0f;
	uint8_t *seen = nullptr;               // shared: planes taken (each segment marks only its own range)
	int16_t *intro = nullptr;              // ENC: 1 + the segment that introduced a plane
	int seg = 0, lo = 0, hi = 0;           // this segment and its plane range
	int nextNew = 0, expectFirst = 0;
	bool bad = false;                      // DEC: the streams contradict themselves
	Model M;
	std::vector<const Plane *> core;
	std::vector<int> pend;
	std::vector<uint8_t> isNew, foreign;
	std::vector<int> absIdx, dupOf, encMode, dupJ;
	std::vector<Plane> vals;
	std::vector<double> recent[RECENT];    // recent brushes' corners
	int recentHead = 0;
	Stats st;
	// ENC: a value's newest plane (any value), by hash; the value is checked in P
	std::vector<uint64_t> kh; std::vector<int32_t> ki; uint64_t kmask = 0;
	void kinit( size_t n ) { size_t sz = 1; while ( sz < n * 2 ) sz <<= 1; kh.assign( sz, 0 ); ki.assign( sz, -1 ); kmask = sz - 1; }
	int kfind( const Plane &p ) const {
		uint64_t h = planeHash( p ) | 1;
		for ( uint64_t s = h & kmask;; s = ( s + 1 ) & kmask ) {
			if ( !kh[s] ) return -1;
			if ( kh[s] == h && !memcmp( &P[ki[s]], &p, 16 ) ) return ki[s];
		}
	}
	void kput( int idx ) {
		uint64_t h = planeHash( P[idx] ) | 1;
		for ( uint64_t s = h & kmask;; s = ( s + 1 ) & kmask ) {
			if ( !kh[s] ) { kh[s] = h; ki[s] = idx; return; }
			if ( kh[s] == h && !memcmp( &P[ki[s]], &P[idx], 16 ) ) { ki[s] = idx; return; }
		}
	}
	// both ways: an axial value's newest plane in this segment (the slot holds the value: one cache line a lookup)
	struct ASlot { Plane v; int32_t idx; };
	std::vector<ASlot> at; uint64_t amask = 0; size_t afill = 0;
	void ainit( size_t sz ) { at.assign( sz, ASlot{ { { 0, 0, 0 }, 0 }, -1 } ); amask = sz - 1; afill = 0; }
	int afind( const Plane &p ) const {
		for ( uint64_t s = planeHash( p ) & amask;; s = ( s + 1 ) & amask ) {
			if ( at[s].idx < 0 ) return -1;
			if ( !memcmp( &at[s].v, &p, 16 ) ) return at[s].idx;
		}
	}
	void aset( const Plane &p, int idx ) {
		for ( uint64_t s = planeHash( p ) & amask;; s = ( s + 1 ) & amask ) {
			if ( at[s].idx < 0 ) { afill++; at[s].v = p; at[s].idx = idx; return; }
			if ( !memcmp( &at[s].v, &p, 16 ) ) { at[s].idx = idx; return; }
		}
	}
	void aput( int idx ) {
		if ( ( afill + 1 ) * 2 > at.size() ) {	// at most half full: grows with what the segment holds
			std::vector<ASlot> old; old.swap( at );
			ainit( old.size() * 2 );
			for ( const ASlot &e : old ) if ( e.idx >= 0 ) aset( e.v, e.idx );
		}
		aset( P[idx], idx );
	}
	void beginSegment( int k, int segLo, int segHi ) {
		seg = k; lo = segLo; hi = segHi; nextNew = lo; expectFirst = 0;
		for ( auto &r : recent ) r.clear();
		recentHead = 0;
		ainit( (size_t)1 << 16 );
	}
};

#define BSPZ_ENC_FAIL( ... ) do { fprintf( stderr, __VA_ARGS__ ); exit( 3 ); } while ( 0 )

static inline bool isAxial( const Plane &p, int &ax ) {
	for ( ax = 0; ax < 3; ax++ )
		if ( ( p.n[ax] == 1.0f || p.n[ax] == -1.0f ) && fbits( p.n[( ax + 1 ) % 3] ) == 0 && fbits( p.n[( ax + 2 ) % 3] ) == 0 ) return true;
	return false;
}

// a normal of a core plane (or a bevel the model missed); `p` holds the truth when encoding, takes the result decoding
template <bool ENC> static void codeNormal( Codec<ENC> &c, State &S, Plane &p, int &kind, int &extra ) {
	float *n = p.n;
	if ( ENC ) {
		kind = -1;
		for ( int ax = 0; ax < 3 && kind < 0; ax++ )
			if ( ( n[ax] == 1.0f || n[ax] == -1.0f ) && fbits( n[( ax + 1 ) % 3] ) == 0 && fbits( n[( ax + 2 ) % 3] ) == 0 ) { kind = K_AXIAL; extra = ax * 2 + ( n[ax] < 0 ); }
		for ( int z = 0; z < 3 && kind < 0; z++ ) {
			int a = ( z + 1 ) % 3, b = ( z + 2 ) % 3;
			if ( fbits( n[z] ) != 0 || fbits( n[a] ) == 0 || fbits( n[b] ) == 0 ) continue;
			int s = fabsf( n[a] ) <= fabsf( n[b] ) ? a : b, l = s == a ? b : a;
			int64_t r = ford( fabsf( n[l] ) ) - ford( predComp( n[s], 0 ) );
			if ( r >= -NRES_MAX && r <= NRES_MAX ) { kind = K_ONEZERO; extra = z * 4 + ( s == a ? 0 : 2 ) + ( n[l] < 0 ); }
		}
		if ( kind < 0 && fbits( n[0] ) && fbits( n[1] ) && fbits( n[2] ) ) {
			int big = 0;
			for ( int k = 1; k < 3; k++ ) if ( fabsf( n[k] ) > fabsf( n[big] ) ) big = k;
			int a = ( big + 1 ) % 3, b = ( big + 2 ) % 3;
			int64_t r = ford( fabsf( n[big] ) ) - ford( predComp( n[a], n[b] ) );
			if ( r >= -NRES_MAX && r <= NRES_MAX ) { kind = K_GENERAL; extra = big * 2 + ( n[big] < 0 ); }
		}
		if ( kind < 0 ) { kind = K_RAW; extra = 0; }
	}
	float t[3];
	if ( kind == K_AXIAL ) {
		int ax = ( extra / 2 ) % 3; t[0] = t[1] = t[2] = 0; t[ax] = ( extra & 1 ) ? -1.0f : 1.0f;
	} else if ( kind == K_ONEZERO ) {
		int z = ( extra / 4 ) % 3, a = ( z + 1 ) % 3, b = ( z + 2 ) % 3, s = ( extra & 2 ) ? b : a, l = s == a ? b : a;
		t[z] = 0; t[s] = c.f32( S_comp1, n[s] );
		float pr = predComp( t[s], 0 );
		float v = unord( ford( pr ) + c.zz( S_nres_core, ENC ? ford( fabsf( n[l] ) ) - ford( pr ) : 0 ) );
		t[l] = ( extra & 1 ) ? -v : v;
	} else if ( kind == K_GENERAL ) {
		int big = ( extra / 2 ) % 3, a = ( big + 1 ) % 3, b = ( big + 2 ) % 3;
		t[a] = c.f32( S_comp2, n[a] ); t[b] = c.f32( S_comp2, n[b] );
		float pr = predComp( t[a], t[b] );
		float v = unord( ford( pr ) + c.zz( S_nres_core, ENC ? ford( fabsf( n[big] ) ) - ford( pr ) : 0 ) );
		t[big] = ( extra & 1 ) ? -v : v;
	} else if ( kind == K_RAW ) {
		for ( int k = 0; k < 3; k++ ) t[k] = c.f32( S_comp2, n[k] );
	} else {
		c.bad = true; t[0] = t[1] = t[2] = 0;
	}
	if ( ENC ) { for ( int k = 0; k < 3; k++ ) if ( !same( t[k], n[k] ) ) BSPZ_ENC_FAIL( "normal rebuild mismatch\n" ); }
	else { for ( int k = 0; k < 3; k++ ) n[k] = t[k]; }
}

// a core plane's distance: through a recent brush's corner, else raw
template <bool ENC> static float codeCoreDist( Codec<ENC> &c, State &S, const Plane &p ) {
	int best = -1; int64_t bestr = 0;
	if ( ENC ) {
		S.st.corTries++;
		int idx = 0;
		for ( int k = 0; k < RECENT; k++ ) {
			const std::vector<double> &rc = S.recent[( S.recentHead - 1 - k + RECENT * 4 ) % RECENT];
			for ( size_t i = 0; i < rc.size(); i += 3, idx++ ) {
				int64_t r = ford( p.d ) - ford( distThrough( p.n, &rc[i] ) );
				if ( llabs( r ) <= COR_MAX && ( best < 0 || llabs( r ) < llabs( bestr ) ) ) { best = idx; bestr = r; }
			}
		}
	}
	uint64_t sel = c.var( S_coridx, best < 0 ? 0 : best + 1 );
	if ( !sel ) return c.f32( S_dist, p.d );
	if ( ENC ) S.st.corHits++;
	uint64_t idx = sel - 1;
	for ( int k = 0; k < RECENT; k++ ) {
		const std::vector<double> &rc = S.recent[( S.recentHead - 1 - k + RECENT * 4 ) % RECENT];
		if ( idx * 3 < rc.size() ) {
			float pr = distThrough( p.n, &rc[idx * 3] );
			return unord( ford( pr ) + c.zz( S_dres_cor, bestr ) );
		}
		idx -= rc.size() / 3;
	}
	if ( ENC ) BSPZ_ENC_FAIL( "corner index out of range\n" );
	c.bad = true;
	return 0;
}

// ENC: 1 + distance back from cur0 for a plane this segment brought before this brush, flipped (copy 0) or
// copied (copy 1); 0 none
static inline uint64_t twinFind( State &S, const Plane &p, int cur0, int &copy ) {
	Plane q; for ( int k = 0; k < 3; k++ ) q.n[k] = 0.0f - p.n[k]; q.d = 0.0f - p.d;
	Plane back; for ( int k = 0; k < 3; k++ ) back.n[k] = 0.0f - q.n[k]; back.d = 0.0f - q.d;
	int j = memcmp( &back, &p, 16 ) ? -1 : S.kfind( q );
	if ( j >= 0 && j < cur0 && S.intro[j] == S.seg + 1 ) { copy = 0; return 1 + (uint64_t)( cur0 - 1 - j ); }
	j = S.kfind( p );
	if ( j >= 0 && j < cur0 && S.intro[j] == S.seg + 1 ) { copy = 1; return 1 + (uint64_t)( cur0 - 1 - j ); }
	return 0;
}
template <bool ENC> static void twinApply( Codec<ENC> &c, State &S, int cur0, int copy, uint64_t v, Plane &t ) {
	v = c.var( S_twin, v - 1 ) + 1;
	if ( !ENC && v > (uint64_t)cur0 ) { c.bad = true; return; }
	t = S.P[cur0 - 1 - (int)( v - 1 )];
	if ( !copy ) { for ( int k = 0; k < 3; k++ ) t.n[k] = 0.0f - t.n[k]; t.d = 0.0f - t.d; S.st.twins++; } else S.st.copies++;
}

// sref codes: 0 the next new plane (cursor); odd 1 + 2k: k back from cur0; even 2 (1 + v): v = 6 x + type,
// 0 known plane x, 1 new plane x, 2 the plane of this brush's side x, 3 a plane of another segment x back from cur0,
// 4 a plane of another segment x, 5 a new plane x outside this segment's range
// encMode: 0 cursor, 1 known, 2 named new, 3 a side's of this brush, 4 another segment's, 5 new outside the range
template <bool ENC> static void codeRef( Codec<ENC> &c, State &S, int cur0, int i, int actual, int encMode, int dupJ ) {
	uint64_t code = 0;
	if ( ENC ) {
		uint64_t v = 0;
		switch ( encMode ) {
		case 0: code = 0; break;
		case 1: if ( actual < cur0 ) code = 1 + (uint64_t)( cur0 - 1 - actual ) * 2; else v = 6 * (uint64_t)actual + 0; break;
		case 2: v = 6 * (uint64_t)actual + 1; break;
		case 3: v = 6 * (uint64_t)dupJ + 2; break;
		case 4: v = actual < cur0 ? 6 * (uint64_t)( cur0 - 1 - actual ) + 3 : 6 * (uint64_t)actual + 4; break;
		case 5: v = 6 * (uint64_t)actual + 5; break;
		}
		if ( encMode >= 2 || ( encMode == 1 && actual >= cur0 ) ) code = 2 * ( 1 + v );
	}
	code = c.var( S_sref, code );
	S.dupOf[i] = -1; S.foreign[i] = 0;
	int64_t x;
	if ( code == 0 ) { S.isNew[i] = 1; S.absIdx[i] = -1; return; }
	if ( code & 1 ) { S.isNew[i] = 0; x = (int64_t)cur0 - 1 - (int64_t)( ( code - 1 ) / 2 ); S.absIdx[i] = (int)x; }
	else {
		uint64_t v = code / 2 - 1;
		int t = (int)( v % 6 );
		uint64_t ux = v / 6;
		if ( ux >= (uint64_t)S.NP ) { c.bad = true; S.isNew[i] = 0; S.absIdx[i] = 0; return; }
		x = (int64_t)ux;
		switch ( t ) {
		case 0: S.isNew[i] = 0; S.absIdx[i] = (int)x; break;
		case 1: S.isNew[i] = 1; S.absIdx[i] = (int)x; if ( x < S.lo || x >= S.hi ) c.bad = true; break;
		case 2: S.isNew[i] = 0; S.absIdx[i] = -1; S.dupOf[i] = (int)x; if ( x >= i ) { c.bad = true; S.dupOf[i] = -1; S.absIdx[i] = 0; } break;
		case 3: S.isNew[i] = 0; x = (int64_t)cur0 - 1 - x; S.absIdx[i] = (int)x; S.foreign[i] = 1; break;
		case 4: S.isNew[i] = 0; S.absIdx[i] = (int)x; S.foreign[i] = 1; break;
		case 5: S.isNew[i] = 1; S.absIdx[i] = (int)x; S.foreign[i] = 2; break;
		}
	}
	if ( S.dupOf[i] < 0 && ( x < 0 || x >= S.NP ) ) { c.bad = true; S.absIdx[i] = 0; }
}

template <bool ENC> static void codeBrush( Codec<ENC> &c, State &S, int b ) {
	Brush &br = S.B[b];
	br.first = (int)( S.expectFirst + c.zz( S_bfirst, (int64_t)br.first - S.expectFirst ) );
	br.num = (int)c.var( S_bnum, (uint64_t)br.num );
	br.shader = (int)c.u8( S_bshader, br.shader );
	if ( !ENC && ( c.bad || br.first < 0 || br.num < 0 || br.num > MAX_BRUSH_SIDES || br.first > S.NS - br.num ) ) { c.bad = true; return; }
	S.expectFirst = br.first + br.num;
	const int n = br.num;
	while ( S.nextNew < S.hi && S.seen[S.nextNew] ) S.nextNew++;
	const int cur0 = S.nextNew;
	S.isNew.assign( n, 0 ); S.absIdx.assign( n, -1 ); S.vals.resize( n ); S.foreign.assign( n, 0 );
	// ENC: which sides introduce a plane, and whether the cursor gives its index (else it is named)
	std::vector<int> &encMode = S.encMode, &dupJ = S.dupJ;
	encMode.assign( n, 1 ); dupJ.assign( n, -1 );
	S.dupOf.assign( n, -1 );
	if ( ENC ) {
		int cur = cur0;
		for ( int i = 0; i < n; i++ ) {
			int p = S.S[br.first + i].plane;
			int earlier = -1;
			for ( int j = 0; j < i && earlier < 0; j++ ) if ( S.S[br.first + j].plane == p ) earlier = j;
			if ( earlier >= 0 && !S.intro[p] ) { encMode[i] = 3; dupJ[i] = earlier; continue; }
			if ( S.intro[p] ) { encMode[i] = S.intro[p] == S.seg + 1 ? 1 : 4; continue; }
			if ( p < S.lo || p >= S.hi ) { encMode[i] = 5; continue; }
			while ( cur < S.hi && S.seen[cur] ) cur++;
			if ( p == cur ) { encMode[i] = 0; cur++; } else { encMode[i] = 2; cur = p + 1; }
		}
	}
	// pass 0: shaders, surfaces; the core sides' references
	for ( int i = 0; i < n; i++ ) {
		Side &s = S.S[br.first + i];
		s.shader = (int)c.u8( S_sshader, s.shader );
		s.surf = (int)c.zz( S_ssurf, s.surf );
		if ( s.shader != S.bev ) codeRef<ENC>( c, S, cur0, i, s.plane, encMode[i], dupJ[i] );
	}
	if ( !ENC && c.bad ) return;
	// pass 1: core values
	S.core.clear();
	for ( int i = 0; i < n; i++ ) {
		const Side &s = S.S[br.first + i];
		if ( s.shader == S.bev ) continue;
		Plane &v = S.vals[i];
		if ( !S.isNew[i] && !S.foreign[i] ) {
			v = S.dupOf[i] >= 0 ? S.vals[S.dupOf[i]] : S.P[S.absIdx[i]];
			if ( S.core.size() < 64 ) S.core.push_back( &v );
			continue;
		}
		const Plane p = ENC ? S.P[s.plane] : Plane();
		int kind = -1, extra = 0, negj = -1, tcopy = 0; uint64_t tv = 0;
		if ( ENC ) {
			for ( size_t j = 0; j < S.core.size() && negj < 0; j++ ) {
				const Plane &q = *S.core[j];
				bool neg = true;
				for ( int k = 0; k < 3 && neg; k++ ) neg = same( p.n[k], -q.n[k] + 0.0f );
				if ( neg ) negj = (int)j;
			}
			if ( negj >= 0 ) {
				const Plane &q = *S.core[negj];
				float preds[4] = { 0, -q.d + S.thick * fabsf( q.n[2] ), -q.d + S.thick, -q.d };
				int64_t bestr = 0; extra = 0;
				for ( int m = 1; m < 4; m++ ) {
					int64_t r = ford( p.d ) - ford( preds[m] );
					if ( r >= -DRES_MAX && r <= DRES_MAX && ( extra == 0 || llabs( r ) < llabs( bestr ) ) ) { extra = m; bestr = r; }
				}
				kind = K_NEG;
			} else if ( ( tv = twinFind( S, p, cur0, tcopy ) ) != 0 ) { kind = K_TWIN; extra = tcopy; }
		}
		unsigned code = c.u8( S_code, ENC ? ( kind >= 0 ? kind | ( extra << 3 ) : C_NORMAL ) : 0 );
		Plane t = p;
		if ( code != C_NORMAL && ( code & 7 ) == K_TWIN ) {
			twinApply<ENC>( c, S, cur0, code >> 3, tv, t );
		} else if ( code != C_NORMAL && ( code & 7 ) == K_NEG ) {
			extra = ( code >> 3 ) & 3;
			unsigned nj = c.u8( S_negidx, negj );
			if ( nj >= S.core.size() ) { c.bad = true; return; }
			const Plane &q = *S.core[nj];
			for ( int k = 0; k < 3; k++ ) t.n[k] = -q.n[k] + 0.0f;
			float preds[4] = { 0, -q.d + S.thick * fabsf( q.n[2] ), -q.d + S.thick, -q.d };
			if ( extra ) t.d = unord( ford( preds[extra] ) + c.zz( S_dres_neg, ENC ? ford( p.d ) - ford( preds[extra] ) : 0 ) );
			else t.d = c.f32( S_dist, p.d );
			S.st.negModes[extra]++; S.st.kinds[K_NEG]++;
		} else if ( code == C_NORMAL ) {
			if ( ENC ) { Plane q = p; codeNormal<ENC>( c, S, q, kind, extra ); c.u8( S_code, kind | ( extra << 3 ) ); }
			else { unsigned k2 = c.u8( S_code ); kind = k2 & 7; extra = k2 >> 3; codeNormal<ENC>( c, S, t, kind, extra ); }
			if ( ENC ) t = p;
			t.d = codeCoreDist<ENC>( c, S, t );
			S.st.kinds[kind & 7]++;
		} else {
			c.bad = true; return;
		}
		if ( ENC && memcmp( &t, &p, 16 ) ) BSPZ_ENC_FAIL( "core plane rebuild mismatch brush %d kind %d\n", b, kind );
		v = t;
		if ( S.core.size() < 64 ) S.core.push_back( &v );
	}
	if ( !ENC && c.bad ) return;
	// pass 2: bevel sides, from the corners
	S.M.build( S.core.data(), (int)S.core.size() );
	Model &M = S.M;
	for ( int i = 0; i < n; i++ ) {
		const Side &s = S.S[br.first + i];
		if ( s.shader != S.bev ) continue;
		const Plane p = ENC ? S.P[s.plane] : Plane();
		int kind = -1, extra = 0, best = -1, pick = 0, tcopy = 0; uint64_t tv = 0;
		bool explicitRef = false, refOnly = false;
		if ( ENC ) {
			int ax;
			if ( M.ok && isAxial( p, ax ) ) {
				int64_t r = ford( p.d ) - ford( M.boxPred( ax, p.n[ax] > 0 ) );
				if ( r >= -DRES_MAX && r <= DRES_MAX ) {
					kind = K_BOX; extra = ax * 2 + ( p.n[ax] < 0 );
					// the implied index: the newest axial plane of this value, else the cursor
					int found = S.afind( p );
					bool implied = found >= 0 ? ( s.plane == found ) : ( encMode[i] == 0 );
					if ( !implied ) {
						if ( encMode[i] == 1 ) refOnly = true;      // a reused plane the value does not name
						else explicitRef = true;
					}
				}
			}
			if ( encMode[i] == 3 || encMode[i] == 4 || ( kind < 0 && encMode[i] == 1 ) ) refOnly = true;
			if ( !refOnly && kind < 0 && ( tv = twinFind( S, p, cur0, tcopy ) ) != 0 ) { kind = K_TWIN; extra = tcopy; }
			if ( !refOnly && kind < 0 && M.ok ) {
				M.candidates();
				int64_t bestc = 0;
				for ( int ci = 0; ci < M.candCount(); ci++ ) {
					Cand cd; if ( !M.candAt( ci, cd ) ) continue;
					int64_t worst = 0; bool okc = true;
					for ( int k = 0; k < 3 && okc; k++ ) {
						if ( ( fbits( cd.n[k] ) == 0 ) != ( fbits( p.n[k] ) == 0 ) || ( cd.n[k] < 0 ) != ( p.n[k] < 0 ) ) okc = false;
						else worst = std::max( worst, (int64_t)llabs( ford( p.n[k] ) - ford( cd.n[k] ) ) );
					}
					if ( okc && worst <= NRES_MAX && ( best < 0 || worst < bestc ) ) { best = ci; bestc = worst; }
				}
				if ( best >= 0 ) {
					Cand cd; M.candAt( best, cd );
					int64_t ra = ford( p.d ) - ford( distThrough( p.n, M.cs[cd.a].v ) );
					int64_t rb = ford( p.d ) - ford( distThrough( p.n, M.cs[cd.b].v ) );
					pick = llabs( rb ) < llabs( ra ) ? 1 : 0;
					int64_t r = pick ? rb : ra;
					if ( r >= -DRES_MAX && r <= DRES_MAX ) { kind = K_EDGE; extra = pick; }
				}
			}
			if ( !refOnly && ( ( kind != K_BOX && encMode[i] == 2 ) || encMode[i] == 5 ) ) explicitRef = true;
		}
		unsigned code = 0;
		if ( ENC ) code = refOnly ? C_REFONLY : ( ( kind >= 0 ? (unsigned)( kind | ( extra << 3 ) ) : C_NORMAL ) | ( explicitRef ? C_EXPLICIT : 0 ) );
		code = c.u8( S_code, code );
		if ( code == C_REFONLY ) {
			codeRef<ENC>( c, S, cur0, i, s.plane, encMode[i], dupJ[i] );
			if ( !S.foreign[i] ) S.vals[i] = S.dupOf[i] >= 0 ? S.vals[S.dupOf[i]] : S.P[S.absIdx[i]];
			continue;
		}
		bool expl = ( code & C_EXPLICIT ) != 0;
		code &= ~C_EXPLICIT;
		if ( expl ) codeRef<ENC>( c, S, cur0, i, s.plane, encMode[i], dupJ[i] );
		Plane t = p;
		if ( code != C_NORMAL && ( code & 7 ) == K_TWIN ) {
			twinApply<ENC>( c, S, cur0, code >> 3, tv, t );
		} else if ( code != C_NORMAL && ( code & 7 ) == K_BOX ) {
			extra = code >> 3;
			int ax = extra / 2;
			if ( !M.ok || ax > 2 ) { c.bad = true; return; }
			t.n[0] = t.n[1] = t.n[2] = 0; t.n[ax] = ( extra & 1 ) ? -1.0f : 1.0f;
			float pr = M.boxPred( ax, !( extra & 1 ) );
			t.d = unord( ford( pr ) + c.zz( S_dres_box, ENC ? ford( p.d ) - ford( pr ) : 0 ) );
			S.st.kinds[K_BOX]++;
			if ( !expl ) S.pend.push_back( i );	// its index: looked up with the brush's others below
		} else if ( code != C_NORMAL && ( code & 7 ) == K_EDGE ) {
			extra = ( code >> 3 ) & 1;
			if ( !M.ok ) { c.bad = true; return; }
			M.candidates();
			uint64_t ci = c.var( S_cidx, (uint64_t)best );
			Cand cd;
			if ( ci >= (uint64_t)M.candCount() || !M.candAt( (int)ci, cd ) ) { c.bad = true; return; }
			for ( int k = 0; k < 3; k++ ) t.n[k] = fbits( cd.n[k] ) ? unord( ford( cd.n[k] ) + c.zz( S_nres_edge, ENC ? ford( p.n[k] ) - ford( cd.n[k] ) : 0 ) ) : cd.n[k];
			float pr = distThrough( t.n, M.cs[extra ? cd.b : cd.a].v );
			t.d = unord( ford( pr ) + c.zz( S_dres_edge, ENC ? ford( p.d ) - ford( pr ) : 0 ) );
			S.st.kinds[K_EDGE]++;
		} else if ( code == C_NORMAL ) {
			if ( ENC ) { Plane q = p; codeNormal<ENC>( c, S, q, kind, extra ); c.u8( S_code, kind | ( extra << 3 ) ); }
			else { unsigned k2 = c.u8( S_code ); kind = k2 & 7; extra = k2 >> 3; codeNormal<ENC>( c, S, t, kind, extra ); }
			if ( ENC ) t = p;
			t.d = c.f32( S_dist, p.d );
			S.st.kinds[kind & 7]++;
		} else {
			c.bad = true; return;
		}
		if ( ENC && memcmp( &t, &p, 16 ) ) BSPZ_ENC_FAIL( "bevel plane rebuild mismatch brush %d kind %d\n", b, kind );
		if ( !expl && ( code == C_NORMAL || ( code & 7 ) != K_BOX ) ) { S.isNew[i] = 1; S.absIdx[i] = -1; }
		S.vals[i] = t;
	}
	if ( !ENC && c.bad ) return;
	// implied box planes, looked up together (the table as it stood before this brush)
	for ( int i : S.pend ) {
		int found = S.afind( S.vals[i] );
		if ( found >= 0 ) { S.isNew[i] = 0; S.absIdx[i] = found; S.st.implied++; }
		else { S.isNew[i] = 1; S.absIdx[i] = -1; }
	}
	S.pend.clear();
	// pass 3: indices in side order
	for ( int i = 0; i < n; i++ ) {
		Side &s = S.S[br.first + i];
		int idx;
		if ( !S.isNew[i] ) idx = S.dupOf[i] >= 0 ? S.S[br.first + S.dupOf[i]].plane : S.absIdx[i];
		else {
			if ( S.absIdx[i] >= 0 ) idx = S.absIdx[i];
			else {
				while ( S.nextNew < S.hi && S.seen[S.nextNew] ) S.nextNew++;
				idx = S.nextNew;
				if ( !ENC && idx >= S.hi ) { c.bad = true; return; }
			}
			if ( !S.foreign[i] ) { S.nextNew = idx + 1; S.seen[idx] = 1; }
			if ( ENC ) {
				S.intro[idx] = (int16_t)( S.seg + 1 );
				if ( memcmp( &S.P[idx], &S.vals[i], 16 ) ) BSPZ_ENC_FAIL( "index rebuild mismatch brush %d side %d\n", b, i );
			} else S.P[idx] = S.vals[i];
			int ax;
			if ( isAxial( S.vals[i], ax ) ) S.aput( idx );
			if ( ENC ) S.kput( idx );
		}
		if ( ENC && idx != s.plane ) BSPZ_ENC_FAIL( "index mismatch brush %d side %d: %d for %d\n", b, i, idx, s.plane );
		s.plane = idx;
	}
	if ( S.bad ) c.bad = true;
	// this brush's corners join the recent ones
	std::vector<double> &rc = S.recent[S.recentHead];
	rc.clear();
	if ( S.M.ok ) for ( auto &k : S.M.cs ) { rc.push_back( k.v[0] ); rc.push_back( k.v[1] ); rc.push_back( k.v[2] ); }
	S.recentHead = ( S.recentHead + 1 ) % RECENT;
}

// ------------------------------------------------------------------ the container
// "BSPZ", u32 version, u32 frame count; per frame (13 bytes) u32 tag (segment << 8 | stream, or TAG_META / TAG_REST),
// u32 raw size, u32 packed size, u8 transposed; then the frames, zstd each, in table order.
// meta (all u32 LE): NP NS NB bevelShader thickBits decodedSize, lump offset/length x 18, segments G, (first brush,
// plane range start) x G + 1, out-of-range planes (count, ascending deltas), orphan sides (count, (index plane shader
// surf)...), literal planes (count, (index 4 floats)...), the map checksum (Com_BlockChecksum of the decoded file),
// chunk hash count and the XXH64 of each 32 MB chunk of the decoded file (u64 each).
struct Frame { uint32_t tag, raw, packed; uint8_t tr; const uint8_t *data; };

struct Info {
	uint32_t NP = 0, NS = 0, NB = 0, bev = 0, total = 0, checksum = 0;
	float thick = 0;
	int off[18] = {}, len[18] = {};
	uint32_t G = 0;
	std::vector<uint32_t> segB, segLo, premark;
	std::vector<uint8_t> meta;
	size_t orphanAt = 0, nOrphan = 0, literalAt = 0, nLiteral = 0;
	std::vector<uint64_t> chunkHash;
	std::vector<Frame> frames;
};

static inline bool isContainer( const void *buf, size_t len ) { return len >= 12 && !memcmp( buf, "BSPZ", 4 ); }

static inline bool unpackFrame( const Frame &f, std::vector<uint8_t> &out ) {
	out.resize( f.raw );
	if ( !f.raw ) return f.packed == 0;
	size_t r = ZSTD_decompress( out.data(), f.raw, f.data, f.packed );
	if ( ZSTD_isError( r ) || r != f.raw ) return false;
	if ( f.tr ) {
		if ( f.raw % 4 ) return false;
		std::vector<uint8_t> t( f.raw ); size_t n = f.raw / 4;
		for ( size_t i = 0; i < n; i++ ) for ( int k = 0; k < 4; k++ ) t[4 * i + k] = out[k * n + i];
		out.swap( t );
	}
	return true;
}

// reads the frame table and the meta frame; false (with err) if it is not a whole, consistent BSPZ
static inline bool readInfo( const uint8_t *q, size_t n, Info &I, char *err, size_t errLen ) {
#define BSPZ_BAD( msg ) do { snprintf( err, errLen, "%s", msg ); return false; } while ( 0 )
	if ( !isContainer( q, n ) ) BSPZ_BAD( "not a BSPZ file" );
	uint32_t ver, nf; memcpy( &ver, q + 4, 4 ); memcpy( &nf, q + 8, 4 );
	if ( ver != VERSION ) BSPZ_BAD( "unknown BSPZ version" );
	if ( nf > 65536 || 12 + (size_t)nf * 13 > n ) BSPZ_BAD( "damaged BSPZ frame table" );
	size_t dpos = 12 + (size_t)nf * 13;
	I.frames.resize( nf );
	for ( uint32_t i = 0; i < nf; i++ ) {
		const uint8_t *e = q + 12 + (size_t)i * 13;
		Frame &f = I.frames[i];
		memcpy( &f.tag, e, 4 ); memcpy( &f.raw, e + 4, 4 ); memcpy( &f.packed, e + 8, 4 ); f.tr = e[12];
		if ( f.packed > n - dpos ) BSPZ_BAD( "truncated BSPZ file" );
		f.data = q + dpos; dpos += f.packed;
	}
	const Frame *mf = nullptr;
	for ( auto &f : I.frames ) if ( f.tag == TAG_META ) mf = &f;
	if ( !mf || mf->raw > ( 256u << 20 ) || !unpackFrame( *mf, I.meta ) ) BSPZ_BAD( "damaged BSPZ meta frame" );
	const std::vector<uint8_t> &m = I.meta;
	size_t mp = 0; bool over = false;
	auto get32 = [&]() -> uint32_t { if ( mp + 4 > m.size() ) { over = true; return 0; } uint32_t v; memcpy( &v, &m[mp], 4 ); mp += 4; return v; };
	I.NP = get32(); I.NS = get32(); I.NB = get32(); I.bev = get32(); I.thick = bitsf( get32() ); I.total = get32();
	for ( int i = 0; i < 18; i++ ) { I.off[i] = (int)get32(); I.len[i] = (int)get32(); }
	I.G = get32();
	if ( over || I.G == 0 || I.G > 4096 ) BSPZ_BAD( "damaged BSPZ meta" );
	I.segB.resize( I.G + 1 ); I.segLo.resize( I.G + 1 );
	for ( uint32_t k = 0; k <= I.G; k++ ) { I.segB[k] = get32(); I.segLo[k] = get32(); }
	uint32_t np = get32();
	if ( over || np > I.NP ) BSPZ_BAD( "damaged BSPZ meta" );
	I.premark.resize( np );
	{ uint64_t prev = 0; for ( uint32_t i = 0; i < np; i++ ) { prev += get32(); if ( prev >= I.NP ) over = true; I.premark[i] = (uint32_t)prev; } }
	I.nOrphan = get32(); I.orphanAt = mp;
	if ( I.nOrphan > ( m.size() - std::min( mp, m.size() ) ) / 16 ) BSPZ_BAD( "damaged BSPZ meta" );
	mp += I.nOrphan * 16;
	I.nLiteral = get32(); I.literalAt = mp;
	if ( I.nLiteral > ( m.size() - std::min( mp, m.size() ) ) / 20 ) BSPZ_BAD( "damaged BSPZ meta" );
	mp += I.nLiteral * 20;
	I.checksum = get32();
	uint32_t nh = get32();
	if ( over || nh > 65536 || mp + (size_t)nh * 8 > m.size() ) BSPZ_BAD( "damaged BSPZ meta" );
	I.chunkHash.resize( nh );
	for ( uint32_t i = 0; i < nh; i++ ) { memcpy( &I.chunkHash[i], &m[mp], 8 ); mp += 8; }
	// the lumps: the three coded ones exactly sized, everything inside the file; the rest frame fills the remainder
	if ( I.total < 8 + 18 * 8 || I.total > 0x7ff00000u ) BSPZ_BAD( "damaged BSPZ meta" );
	const uint64_t want[3] = { (uint64_t)I.NP * 16, (uint64_t)I.NB * 12, (uint64_t)I.NS * 12 };
	const int coded[3] = { 2, 8, 9 };
	uint64_t codedBytes = 0;
	for ( int k = 0; k < 3; k++ ) {
		int L = coded[k];
		if ( I.off[L] < 0 || (uint64_t)I.len[L] != want[k] || (uint64_t)I.off[L] + (uint64_t)I.len[L] > I.total || ( I.off[L] & 3 ) ) BSPZ_BAD( "damaged BSPZ lump table" );
		codedBytes += (uint64_t)I.len[L];
		for ( int j = 0; j < k; j++ ) {
			int M2 = coded[j];
			if ( I.len[L] && I.len[M2] && I.off[L] < I.off[M2] + I.len[M2] && I.off[M2] < I.off[L] + I.len[L] ) BSPZ_BAD( "damaged BSPZ lump table" );
		}
	}
	const Frame *rf = nullptr;
	for ( auto &f : I.frames ) if ( f.tag == TAG_REST ) rf = &f;
	if ( !rf || (uint64_t)rf->raw + codedBytes != I.total ) BSPZ_BAD( "damaged BSPZ rest frame" );
	if ( nh != ( ( I.total + ( 1u << HASH_CHUNK_LOG2 ) - 1 ) >> HASH_CHUNK_LOG2 ) ) BSPZ_BAD( "damaged BSPZ hashes" );
	if ( I.segB[0] != 0 || I.segB[I.G] != I.NB || I.segLo[0] != 0 || I.segLo[I.G] != I.NP ) BSPZ_BAD( "damaged BSPZ segments" );
	for ( uint32_t k = 0; k < I.G; k++ ) if ( I.segB[k] > I.segB[k + 1] || I.segLo[k] > I.segLo[k + 1] ) BSPZ_BAD( "damaged BSPZ segments" );
	uint64_t segRaw = 0;
	for ( auto &f : I.frames ) {
		if ( f.tag == TAG_META || f.tag == TAG_REST ) continue;
		if ( ( f.tag >> 8 ) >= I.G || ( f.tag & 0xff ) >= S_COUNT ) BSPZ_BAD( "damaged BSPZ frame table" );
		segRaw += f.raw;
	}
	if ( segRaw > I.total ) BSPZ_BAD( "damaged BSPZ frame table" );	// (the symbols are far smaller than what they code)
	if ( over ) BSPZ_BAD( "damaged BSPZ meta" );
	return true;
#undef BSPZ_BAD
}

// decodes the container into out (info.total bytes) on up to `threads` threads; false (with err) if anything fails,
// including the decoded file's hashes
static inline bool decode( const uint8_t *q, size_t n, uint8_t *out, size_t outLen, int threads, char *err, size_t errLen ) {
	Info I;
	if ( !readInfo( q, n, I, err, errLen ) ) return false;
	if ( outLen != I.total ) { snprintf( err, errLen, "BSPZ: wrong output size" ); return false; }
	const int *off = I.off, *len = I.len;
	const size_t total = I.total;
	Plane *P = (Plane *)( out + off[2] ); Side *SD = (Side *)( out + off[9] ); Brush *B = (Brush *)( out + off[8] );
	std::unique_ptr<uint8_t[]> seenBuf( new uint8_t[I.NP ? I.NP : 1] );
	uint8_t *seen = seenBuf.get();
	memset( seen, 0, I.NP );
	for ( uint32_t x : I.premark ) seen[x] = 1;
	// orphan sides (in no brush) and literal planes (in no side) are stored as they are
	for ( size_t i = 0; i < I.nOrphan; i++ ) {
		uint32_t v[4]; memcpy( v, &I.meta[I.orphanAt + i * 16], 16 );
		if ( v[0] >= I.NS ) { snprintf( err, errLen, "damaged BSPZ meta" ); return false; }
		SD[v[0]].plane = (int32_t)v[1]; SD[v[0]].shader = (int32_t)v[2]; SD[v[0]].surf = (int32_t)v[3];
	}
	for ( size_t i = 0; i < I.nLiteral; i++ ) {
		uint32_t k; memcpy( &k, &I.meta[I.literalAt + i * 20], 4 );
		if ( k >= I.NP ) { snprintf( err, errLen, "damaged BSPZ meta" ); return false; }
		memcpy( &P[k], &I.meta[I.literalAt + i * 20 + 4], 16 );
		seen[k] = 1;
	}
	std::vector<std::vector<const Frame *>> segFrames( I.G );
	const Frame *rf = nullptr;
	for ( auto &f : I.frames ) {
		if ( f.tag == TAG_REST ) rf = &f;
		else if ( f.tag != TAG_META ) segFrames[f.tag >> 8].push_back( &f );
	}
	// the segments and the rest frame as jobs; then the chunk hashes
	std::atomic<int> next( 0 ), failed( 0 );
	const int G = (int)I.G;
	auto work = [&]() { try {
		std::vector<uint8_t> st[S_COUNT];
		std::unique_ptr<State> S;
		for ( ;; ) {
			int k = next++;
			if ( k > G || failed ) return;
			if ( k == G ) {
				std::vector<uint8_t> rest;
				if ( !rf || !unpackFrame( *rf, rest ) ) { failed = 1; continue; }
				size_t ri = 0;
				for ( size_t i = 0; i < total; ) {
					int l = -1;
					for ( int L : { 2, 8, 9 } ) if ( (int)i == off[L] && len[L] ) l = L;
					if ( l >= 0 ) { i += (size_t)len[l]; continue; }
					size_t run = total - i;
					for ( int L : { 2, 8, 9 } ) if ( len[L] && (size_t)off[L] > i ) run = std::min( run, (size_t)off[L] - i );
					if ( ri + run > rest.size() ) { failed = 1; break; }
					memcpy( out + i, &rest[ri], run ); i += run; ri += run;
				}
				continue;
			}
			for ( auto &v : st ) v.clear();
			bool okf = true;
			for ( const Frame *f : segFrames[k] ) okf = okf && unpackFrame( *f, st[f->tag & 0xff] );
			if ( !okf ) { failed = 1; continue; }
			if ( !S ) S.reset( new State );
			S->P = P; S->S = SD; S->B = B; S->NP = (int)I.NP; S->NS = (int)I.NS; S->NB = (int)I.NB;
			S->bev = (int)I.bev; S->thick = I.thick; S->seen = seen; S->bad = false;
			S->beginSegment( k, (int)I.segLo[k], (int)I.segLo[k + 1] );
			Codec<false> c;
			for ( int s = 0; s < S_COUNT; s++ ) { c.r[s] = st[s].data(); c.rn[s] = st[s].size(); }
			for ( uint32_t b = I.segB[k]; b < I.segB[k + 1] && !c.bad; b++ ) codeBrush<false>( c, *S, (int)b );
			if ( c.bad ) failed = 1;
		}
	} catch ( ... ) { failed = 2; } };	// (an allocation failing in a thread must not end the process)
	if ( threads < 1 ) threads = 1;
	threads = std::min( threads, G + 1 );
	{
		std::vector<std::thread> th;
		for ( int i = 1; i < threads; i++ ) th.emplace_back( work );
		work();
		for ( auto &t : th ) t.join();
	}
	if ( failed ) { snprintf( err, errLen, failed == 2 ? "BSPZ: out of memory" : "BSPZ: damaged streams" ); return false; }
	std::atomic<int> nextChunk( 0 ), mismatch( 0 );
	const int nh = (int)I.chunkHash.size();
	auto hashWork = [&]() {
		for ( ;; ) {
			int k = nextChunk++;
			if ( k >= nh ) return;
			size_t a = (size_t)k << HASH_CHUNK_LOG2, e = std::min( total, a + ( (size_t)1 << HASH_CHUNK_LOG2 ) );
			if ( ZSTD_XXH64( out + a, e - a, 0 ) != I.chunkHash[k] ) mismatch = 1;
		}
	};
	{
		std::vector<std::thread> th;
		for ( int i = 1; i < std::min( threads, nh ); i++ ) th.emplace_back( hashWork );
		hashWork();
		for ( auto &t : th ) t.join();
	}
	if ( mismatch ) { snprintf( err, errLen, "BSPZ: the decoded map does not match its hashes (a build that fuses multiply-adds?)" ); return false; }
	return true;
}

} // namespace bspz

#endif // BSPZ_CODEC_H
