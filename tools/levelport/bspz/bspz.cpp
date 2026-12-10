// bspz: the BSPZ encoder (and a decoder check). The codec itself is codemp/qcommon/bspz_codec.h, shared with the
// engine, so the two read and write the same symbols. docs/levelport-bspz.md describes the format.
//   bspz encode <in.bsp> <dir> [segs=48]   streams per segment (<dir>/sNN/<stream>.bin), rest.bin, meta.bin
//   bspz check <in.bspz> [out.bsp] [threads]   decodes a container (pack.py writes it) and times it
// Build: build.bat (MSVC, with lib/zstd's decoder). Don't build it with -ffp-contract=fast or /fp:fast.
#define NOMINMAX
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#else
#include <sys/stat.h>
#endif
#include <chrono>
#include <string>
#include "../../../codemp/qcommon/bspz_codec.h"

using namespace bspz;
typedef std::vector<uint8_t> Buf;

static Buf readFile( const char *p ) {
	FILE *f = fopen( p, "rb" ); if ( !f ) { fprintf( stderr, "cannot read %s\n", p ); exit( 1 ); }
	fseek( f, 0, SEEK_END ); long long n = _ftelli64( f ); fseek( f, 0, SEEK_SET );
	Buf b( (size_t)n ); if ( n && fread( b.data(), 1, (size_t)n, f ) != (size_t)n ) { fprintf( stderr, "short read %s\n", p ); exit( 1 ); }
	fclose( f ); return b;
}
static void writeFile( const std::string &p, const Buf &b ) {
	FILE *f = fopen( p.c_str(), "wb" ); if ( !f ) { fprintf( stderr, "cannot write %s\n", p.c_str() ); exit( 1 ); }
	if ( !b.empty() ) fwrite( b.data(), 1, b.size(), f ); fclose( f );
}
static void makeDir( const std::string &p ) {
#ifdef _WIN32
	_mkdir( p.c_str() );
#else
	mkdir( p.c_str(), 0755 );
#endif
}
static void put32( Buf &b, uint32_t v ) { for ( int i = 0; i < 4; i++ ) b.push_back( (uint8_t)( v >> ( 8 * i ) ) ); }

// the engine's Com_BlockChecksum: MD4 (RFC 1320) of the file, its four digest words xored
static uint32_t blockChecksum( const uint8_t *data, size_t len ) {
	uint32_t A = 0x67452301, B = 0xefcdab89, C = 0x98badcfe, D = 0x10325476;
	auto rol = []( uint32_t x, int s ) { return ( x << s ) | ( x >> ( 32 - s ) ); };
	auto block = [&]( const uint8_t *p ) {
		uint32_t X[16];
		for ( int i = 0; i < 16; i++ ) X[i] = p[4 * i] | ( p[4 * i + 1] << 8 ) | ( p[4 * i + 2] << 16 ) | ( (uint32_t)p[4 * i + 3] << 24 );
		uint32_t a = A, b = B, c = C, d = D;
		static const int r1[4] = { 3, 7, 11, 19 }, r2[4] = { 3, 5, 9, 13 }, r3[4] = { 3, 9, 11, 15 };
		static const int o3[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
		for ( int i = 0; i < 16; i++ ) {
			uint32_t f = ( b & c ) | ( ~b & d ), t = rol( a + f + X[i], r1[i & 3] );
			a = d; d = c; c = b; b = t;
		}
		for ( int i = 0; i < 16; i++ ) {
			int k = ( i & 3 ) * 4 + ( i >> 2 );
			uint32_t g = ( b & c ) | ( b & d ) | ( c & d ), t = rol( a + g + X[k] + 0x5a827999, r2[i & 3] );
			a = d; d = c; c = b; b = t;
		}
		for ( int i = 0; i < 16; i++ ) {
			uint32_t h = b ^ c ^ d, t = rol( a + h + X[o3[i]] + 0x6ed9eba1, r3[i & 3] );
			a = d; d = c; c = b; b = t;
		}
		A += a; B += b; C += c; D += d;
	};
	size_t i = 0;
	for ( ; i + 64 <= len; i += 64 ) block( data + i );
	uint8_t tail[128] = {};
	size_t r = len - i;
	memcpy( tail, data + i, r );
	tail[r] = 0x80;
	uint32_t bits = (uint32_t)len * 8;	// as the engine: the length in 32 bits
	size_t tl = r <= 55 ? 64 : 128;
	for ( int k = 0; k < 4; k++ ) tail[tl - 8 + k] = (uint8_t)( bits >> ( 8 * k ) );
	block( tail ); if ( tl == 128 ) block( tail + 64 );
	return A ^ B ^ C ^ D;
}

static int encode( const char *src, const char *dir, int NG ) {
	Buf file = readFile( src );
	if ( file.size() < 8 + 18 * 8 || memcmp( file.data(), "RBSP", 4 ) ) { fprintf( stderr, "%s: not an RBSP\n", src ); return 1; }
	int off[18], len[18];
	for ( int i = 0; i < 18; i++ ) { memcpy( &off[i], file.data() + 8 + 8 * i, 4 ); memcpy( &len[i], file.data() + 12 + 8 * i, 4 ); }
	State S;
	std::vector<Plane> P( len[2] / 16 ); memcpy( P.data(), file.data() + off[2], P.size() * 16 );
	std::vector<Brush> B( len[8] / 12 ); memcpy( B.data(), file.data() + off[8], B.size() * 12 );
	std::vector<Side> SD( len[9] / 12 ); memcpy( SD.data(), file.data() + off[9], SD.size() * 12 );
	S.P = P.data(); S.B = B.data(); S.S = SD.data(); S.NP = (int)P.size(); S.NB = (int)B.size(); S.NS = (int)SD.size();
	S.bev = -1;
	for ( int i = 0; i < len[1] / 72; i++ ) if ( !strcmp( (const char *)( file.data() + off[1] + 72 * i ), "noshader" ) ) S.bev = i;
	S.thick = 8.0f;
	NG = std::max( 1, std::min( NG, S.NB ? S.NB : 1 ) );
	std::vector<int> segB( NG + 1 );
	for ( int k = 0; k <= NG; k++ ) segB[k] = (int)( (int64_t)S.NB * k / NG );
	// planes no brush side introduces are literal; each plane's introducing segment
	std::vector<uint8_t> sideInBrush( S.NS, 0 );
	std::vector<int> introSeg( S.NP, -1 );
	for ( int k = 0; k < NG; k++ ) for ( int b = segB[k]; b < segB[k + 1]; b++ ) {
		if ( B[b].first < 0 || B[b].num < 0 || B[b].num > MAX_BRUSH_SIDES || B[b].first + B[b].num > S.NS ) { fprintf( stderr, "brush %d: sides out of range\n", b ); return 1; }
		for ( int i = 0; i < B[b].num; i++ ) {
			int p = SD[B[b].first + i].plane; sideInBrush[B[b].first + i] = 1;
			if ( p < 0 || p >= S.NP ) { fprintf( stderr, "side %d: plane out of range\n", B[b].first + i ); return 1; }
			if ( introSeg[p] < 0 ) introSeg[p] = k;
		}
	}
	// each segment's plane range starts near its lowest introduced plane (a few strays are named as out of range)
	std::vector<int> lo( NG + 1 ); lo[0] = 0; lo[NG] = S.NP;
	{
		std::vector<std::vector<int>> per( NG );
		for ( int i = 0; i < S.NP; i++ ) if ( introSeg[i] >= 0 ) per[introSeg[i]].push_back( i );
		for ( int k = 1; k < NG; k++ ) {
			auto &v = per[k]; size_t q = v.size() / 2000;
			if ( v.empty() ) { lo[k] = lo[k - 1]; continue; }
			std::nth_element( v.begin(), v.begin() + q, v.end() );
			lo[k] = std::max( lo[k - 1], v[q] );
		}
	}
	std::vector<uint8_t> seen( S.NP, 0 );
	std::vector<int16_t> intro( S.NP, 0 );
	std::vector<int> premark;
	for ( int i = 0; i < S.NP; i++ ) {
		if ( introSeg[i] < 0 ) { seen[i] = 1; continue; }
		int own = (int)( std::upper_bound( lo.begin(), lo.end(), i ) - lo.begin() ) - 1;
		if ( own != introSeg[i] ) { seen[i] = 1; premark.push_back( i ); }
	}
	S.seen = seen.data(); S.intro = intro.data();
	S.kinit( S.NP );
	std::string d = dir;
	makeDir( d );
	for ( int k = 0; k < NG; k++ ) {
		S.beginSegment( k, lo[k], lo[k + 1] );
		Buf streams[S_COUNT];
		Codec<true> c; c.w = streams;
		for ( int b = segB[k]; b < segB[k + 1]; b++ ) codeBrush<true>( c, S, b );
		char sub[64]; snprintf( sub, sizeof( sub ), "/s%02d", k );
		std::string sd = d + sub;
		makeDir( sd );
		for ( int s = 0; s < S_COUNT; s++ ) writeFile( sd + "/" + streamNames[s] + ".bin", streams[s] );
	}
	Buf meta;
	put32( meta, S.NP ); put32( meta, S.NS ); put32( meta, S.NB ); put32( meta, (uint32_t)S.bev ); put32( meta, fbits( S.thick ) );
	put32( meta, (uint32_t)file.size() );
	for ( int i = 0; i < 18; i++ ) { put32( meta, off[i] ); put32( meta, len[i] ); }
	put32( meta, NG );
	for ( int k = 0; k <= NG; k++ ) { put32( meta, segB[k] ); put32( meta, lo[k] ); }
	put32( meta, (uint32_t)premark.size() );
	{ int prev = 0; for ( int x : premark ) { put32( meta, x - prev ); prev = x; } }
	int nOrphan = 0; for ( int i = 0; i < S.NS; i++ ) nOrphan += !sideInBrush[i];
	put32( meta, nOrphan );
	for ( int i = 0; i < S.NS; i++ ) if ( !sideInBrush[i] ) { put32( meta, i ); put32( meta, SD[i].plane ); put32( meta, SD[i].shader ); put32( meta, SD[i].surf ); }
	int nLit = 0; for ( int i = 0; i < S.NP; i++ ) nLit += introSeg[i] < 0;
	put32( meta, nLit );
	for ( int i = 0; i < S.NP; i++ ) if ( introSeg[i] < 0 ) { put32( meta, i ); for ( int k = 0; k < 4; k++ ) put32( meta, fbits( ( &P[i].n[0] )[k] ) ); }
	const uint32_t checksum = blockChecksum( file.data(), file.size() );
	put32( meta, checksum );
	const size_t chunk = (size_t)1 << HASH_CHUNK_LOG2;
	const uint32_t nh = (uint32_t)( ( file.size() + chunk - 1 ) / chunk );
	put32( meta, nh );
	for ( uint32_t i = 0; i < nh; i++ ) {
		size_t a = (size_t)i * chunk, e = std::min( file.size(), a + chunk );
		uint64_t h = ZSTD_XXH64( file.data() + a, e - a, 0 );
		for ( int k = 0; k < 8; k++ ) meta.push_back( (uint8_t)( h >> ( 8 * k ) ) );
	}
	Buf rest;
	rest.reserve( file.size() - P.size() * 16 - B.size() * 12 - SD.size() * 12 );
	for ( size_t i = 0; i < file.size(); ) {
		int l = -1;
		for ( int k : { 2, 8, 9 } ) if ( (int)i == off[k] && len[k] ) l = k;
		if ( l >= 0 ) { i += len[l]; continue; }
		rest.push_back( file[i] ); i++;
	}
	writeFile( d + "/rest.bin", rest );
	writeFile( d + "/meta.bin", meta );
	const char *kn[] = { "axial", "neg", "onezero", "general", "raw", "box", "edge" };
	printf( "planes %d sides %d brushes %d; %d segments, out-of-range planes %d; orphan sides %d, literal planes %d; checksum %u\n",
		S.NP, S.NS, S.NB, NG, (int)premark.size(), nOrphan, nLit, checksum );
	for ( int k = 0; k < 7; k++ ) printf( "  %-8s %lld\n", kn[k], S.st.kinds[k] );
	printf( "  twins %lld copies %lld implied box refs %lld\n", S.st.twins, S.st.copies, S.st.implied );
	return 0;
}

static int check( const char *src, const char *dst, int threads ) {
	Buf file = readFile( src );
	Info I; char err[256];
	if ( !readInfo( file.data(), file.size(), I, err, sizeof( err ) ) ) { fprintf( stderr, "%s\n", err ); return 2; }
	std::unique_ptr<uint8_t[]> out( new uint8_t[I.total] );
	auto t0 = std::chrono::steady_clock::now();
	bool ok = decode( file.data(), file.size(), out.get(), I.total, threads, err, sizeof( err ) );
	double ms = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - t0 ).count();
	if ( !ok ) { fprintf( stderr, "%s\n", err ); return 2; }
	printf( "decoded %u bytes in %.0f ms on %d threads, hashes match; checksum %u\n", I.total, ms, threads, I.checksum );
	if ( dst ) writeFile( dst, Buf( out.get(), out.get() + I.total ) );
	return 0;
}

int main( int argc, char **argv ) {
	int segs = 48;
	for ( int i = 4; i < argc; i++ ) if ( !strncmp( argv[i], "segs=", 5 ) ) segs = atoi( argv[i] + 5 );
	if ( argc >= 4 && !strcmp( argv[1], "encode" ) ) return encode( argv[2], argv[3], segs );
	if ( argc >= 3 && !strcmp( argv[1], "check" ) ) return check( argv[2], argc >= 4 && strcmp( argv[3], "-" ) ? argv[3] : nullptr, argc >= 5 ? atoi( argv[4] ) : (int)std::thread::hardware_concurrency() );
	fprintf( stderr, "usage: bspz encode in.bsp dir [segs=N] | check in.bspz [out.bsp|-] [threads]\n" );
	return 1;
}
