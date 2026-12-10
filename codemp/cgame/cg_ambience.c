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

// cg_ambience.c -- a map's ambience from maps/<map>.amb, played by the client with no entities: areas (a polygon and a
// height band) heard from their nearest point or all round you when you are inside, point emitters, random one-shots
// at their own gaps, the four-channel crowd murmur round the listener, each with its own reach and falloff curve, and
// hours of the day (the renderer's clock, r_sceneHour). Made by tools/levelport/w3ambience.py from The Witcher 3's
// ambience, but nothing here is game specific.
//
// The engine's own falloff (full volume to 256 units, gone by ~1,500) is bypassed: each sound is placed in its true
// direction inside the engine's full-volume radius and given the volume this file's curve gives for its distance.
//
// File, one statement a line, # comments, distances in map units:
//   amb 1
//   snd <i> <path> <length ms>                         a sound (registered at map load)
//   set <i> <kind> <gain> <reach> <hourOn> <hourOff> <gapMin ms> <gapMax ms> <volRand> <flags> <n> <snd> ...
//                                                      kind: loop | grains | walla (four sounds: FL FR RL RR);
//                                                      gain linear; hours 0..24 (on == off: always); gaps between
//                                                      one-shots (grains); volRand: a one-shot's gain varies by up
//                                                      to this share; flags 1: an interior (heard only inside),
//                                                      2: a one-shot's gap runs from its start (not its end),
//                                                      4: one-shots fall round the listener (3-17 m), not the area
//   curve <set> <n> <d> <gain> ...                     the gain by distance as a share of reach 0..1 (default: the
//                                                      engine-like curve (1 - d/reach)^2)
//   zone <set> <zmin> <zmax> <n> <x> <y> ...           an area of that set
//   point <set> <x> <y> <z>                            a point of that set
//   reverb <set> <preset>                              while you are inside one of the set's areas, the room reverb
//                                                      is this preset (OpenAL, maps without room data; the names
//                                                      are the EFX ones, e.g. stoneroom, as in snd_al_presets.h)

#include "cg_local.h"

#define AMB_MIN( a, b )		( ( a ) < ( b ) ? ( a ) : ( b ) )
#define AMB_MAX( a, b )		( ( a ) > ( b ) ? ( a ) : ( b ) )
#define AMB_MAX_SOUNDS		1024
#define AMB_MAX_SETS		256
#define AMB_MAX_INST		2048
#define AMB_MAX_PTS			16384
#define AMB_MAX_CURVE		8
#define AMB_MAX_SET_SOUNDS	48
#define AMB_NEAR			200.0f		// inside the engine's full-volume radius (256 + its margin)
#define AMB_INSIDE_BAND		64.0f		// a zone's height band is this much taller each way before it counts as left

typedef enum { AMB_LOOP, AMB_GRAINS, AMB_WALLA } ambKind_t;

typedef struct {
	sfxHandle_t	sfx;
	int			lengthMs;
} ambSound_t;

typedef struct {
	ambKind_t	kind;
	float		gain, reach, hourOn, hourOff, volRand;
	int			gapMin, gapMax, flags;
	int			numSounds;
	short		sounds[AMB_MAX_SET_SOUNDS];
	int			numCurve;
	float		curveD[AMB_MAX_CURVE], curveG[AMB_MAX_CURVE];
	// state
	float		fade;			// 0..1 by the hours
	int			nextGrain;		// cg.time of the next one-shot
	int			lastGrain;		// the last one-shot's sound (no immediate repeat)
	char		reverb[32];		// a reverb preset inside its areas ("" none)
} ambSet_t;

typedef struct {
	short		set;
	short		numPts;			// 0: a point
	int			firstPt;
	float		zmin, zmax;		// a point: z in zmin
	float		mins[2], maxs[2];
} ambInst_t;

static ambSound_t	amb_sounds[AMB_MAX_SOUNDS];
static ambSet_t		amb_sets[AMB_MAX_SETS];
static ambInst_t	amb_inst[AMB_MAX_INST];
static float		amb_pts[AMB_MAX_PTS][2];
static int			amb_numSounds, amb_numSets, amb_numInst, amb_numPts;
static qboolean		amb_loaded;
static int			amb_lastTime;
static float		amb_hour = -1.0f;
static int			amb_hourTime;
static char			amb_reverb[32];		// the preset last given to the engine
static qboolean		amb_hasReverb;		// some set names one

static vmCvar_t		cg_ambience;
static vmCvar_t		cg_ambienceVolume;
static vmCvar_t		cg_ambienceLoops;
static vmCvar_t		cg_ambienceDebug;

static qboolean CG_Ambience_Api( void ) {
	char api[16];

	trap->Cvar_VariableStringBuffer( "cl_cgameSoundApi", api, sizeof( api ) );	// the import table is that long
	return (qboolean)( atoi( api ) >= 1 && trap->ext.S_AddAmbientLoopingSound && trap->ext.S_StartAmbientSound );
}

// the engine's reverb import (cl_cgameReverbApi), read only when the engine says its table is that long
static void CG_Ambience_SetReverb( const char *preset ) {
	char api[16];

	if ( !Q_stricmp( preset, amb_reverb ) ) {
		return;
	}
	Q_strncpyz( amb_reverb, preset, sizeof( amb_reverb ) );
	trap->Cvar_VariableStringBuffer( "cl_cgameReverbApi", api, sizeof( api ) );
	if ( atoi( api ) >= 1 && trap->ext.S_SetReverbPreset ) {
		trap->ext.S_SetReverbPreset( preset );
	}
	if ( cg_ambienceDebug.integer ) {
		trap->Print( "amb reverb \"%s\"\n", preset );
	}
}

static char *CG_Ambience_Word( char **p ) {
	char *s = *p, *w;

	while ( *s == ' ' || *s == '\t' ) s++;
	if ( !*s ) {
		*p = s;
		return NULL;
	}
	w = s;
	while ( *s && *s != ' ' && *s != '\t' ) s++;
	if ( *s ) *s++ = 0;
	*p = s;
	return w;
}

static float CG_Ambience_Float( char **p ) {
	const char *w = CG_Ambience_Word( p );
	return w ? (float)atof( w ) : 0.0f;
}

static int CG_Ambience_Int( char **p ) {
	const char *w = CG_Ambience_Word( p );
	return w ? atoi( w ) : 0;
}

// one statement; qfalse on a malformed line (reported, the rest still loads)
static qboolean CG_Ambience_Line( char *line ) {
	char *p = line;
	const char *cmd = CG_Ambience_Word( &p );
	int i, n;

	if ( !cmd || cmd[0] == '#' || !Q_stricmp( cmd, "amb" ) ) {
		return qtrue;
	}
	if ( !Q_stricmp( cmd, "snd" ) ) {
		const char *path;
		i = CG_Ambience_Int( &p );
		path = CG_Ambience_Word( &p );
		if ( i < 0 || i >= AMB_MAX_SOUNDS || !path ) return qfalse;
		amb_sounds[i].sfx = trap->S_RegisterSound( path );
		amb_sounds[i].lengthMs = CG_Ambience_Int( &p );
		amb_numSounds = AMB_MAX( amb_numSounds, i + 1 );
		return qtrue;
	}
	if ( !Q_stricmp( cmd, "set" ) ) {
		const char *kind;
		ambSet_t *s;
		i = CG_Ambience_Int( &p );
		if ( i < 0 || i >= AMB_MAX_SETS ) return qfalse;
		s = &amb_sets[i];
		memset( s, 0, sizeof( *s ) );
		kind = CG_Ambience_Word( &p );
		if ( !kind ) return qfalse;
		s->kind = !Q_stricmp( kind, "grains" ) ? AMB_GRAINS : !Q_stricmp( kind, "walla" ) ? AMB_WALLA : AMB_LOOP;
		s->gain = CG_Ambience_Float( &p );
		s->reach = CG_Ambience_Float( &p );
		s->hourOn = CG_Ambience_Float( &p );
		s->hourOff = CG_Ambience_Float( &p );
		s->gapMin = CG_Ambience_Int( &p );
		s->gapMax = CG_Ambience_Int( &p );
		s->volRand = CG_Ambience_Float( &p );
		s->flags = CG_Ambience_Int( &p );
		n = CG_Ambience_Int( &p );
		for ( s->numSounds = 0; s->numSounds < n && s->numSounds < AMB_MAX_SET_SOUNDS; s->numSounds++ ) {
			const int k = CG_Ambience_Int( &p );
			if ( k < 0 || k >= amb_numSounds ) return qfalse;
			s->sounds[s->numSounds] = (short)k;
		}
		s->lastGrain = -1;
		s->fade = -1.0f;	// set on the first frame without a fade
		amb_numSets = AMB_MAX( amb_numSets, i + 1 );
		return s->reach > 0.0f && s->numSounds > 0 && ( s->kind != AMB_WALLA || s->numSounds == 4 );
	}
	if ( !Q_stricmp( cmd, "reverb" ) ) {
		const char *preset;
		i = CG_Ambience_Int( &p );
		preset = CG_Ambience_Word( &p );
		if ( i < 0 || i >= amb_numSets || !preset ) return qfalse;
		Q_strncpyz( amb_sets[i].reverb, preset, sizeof( amb_sets[i].reverb ) );
		amb_hasReverb = qtrue;
		return qtrue;
	}
	if ( !Q_stricmp( cmd, "curve" ) ) {
		ambSet_t *s;
		i = CG_Ambience_Int( &p );
		if ( i < 0 || i >= amb_numSets ) return qfalse;
		s = &amb_sets[i];
		n = CG_Ambience_Int( &p );
		for ( s->numCurve = 0; s->numCurve < n && s->numCurve < AMB_MAX_CURVE; s->numCurve++ ) {
			s->curveD[s->numCurve] = CG_Ambience_Float( &p );
			s->curveG[s->numCurve] = CG_Ambience_Float( &p );
		}
		return qtrue;
	}
	if ( !Q_stricmp( cmd, "zone" ) || !Q_stricmp( cmd, "point" ) ) {
		ambInst_t *in;
		if ( amb_numInst >= AMB_MAX_INST ) return qfalse;
		in = &amb_inst[amb_numInst];
		memset( in, 0, sizeof( *in ) );
		i = CG_Ambience_Int( &p );
		if ( i < 0 || i >= amb_numSets ) return qfalse;
		in->set = (short)i;
		if ( !Q_stricmp( cmd, "point" ) ) {
			in->mins[0] = in->maxs[0] = CG_Ambience_Float( &p );
			in->mins[1] = in->maxs[1] = CG_Ambience_Float( &p );
			in->zmin = in->zmax = CG_Ambience_Float( &p );
			in->numPts = 0;
		} else {
			in->zmin = CG_Ambience_Float( &p );
			in->zmax = CG_Ambience_Float( &p );
			n = CG_Ambience_Int( &p );
			if ( n < 3 || amb_numPts + n > AMB_MAX_PTS ) return qfalse;
			in->firstPt = amb_numPts;
			in->numPts = (short)n;
			in->mins[0] = in->mins[1] = 1e30f;
			in->maxs[0] = in->maxs[1] = -1e30f;
			for ( int k = 0; k < n; k++ ) {
				float *pt = amb_pts[amb_numPts++];
				pt[0] = CG_Ambience_Float( &p );
				pt[1] = CG_Ambience_Float( &p );
				in->mins[0] = AMB_MIN( in->mins[0], pt[0] ); in->maxs[0] = AMB_MAX( in->maxs[0], pt[0] );
				in->mins[1] = AMB_MIN( in->mins[1], pt[1] ); in->maxs[1] = AMB_MAX( in->maxs[1], pt[1] );
			}
		}
		amb_numInst++;
		return qtrue;
	}
	return qfalse;
}

void CG_Ambience_Init( void ) {
	fileHandle_t f;
	char name[MAX_QPATH], *buf, *line, *next;
	int len, bad = 0, lineNum = 0;

	trap->Cvar_Register( &cg_ambience, "cg_ambience", "1", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_ambienceVolume, "cg_ambienceVolume", "1", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_ambienceLoops, "cg_ambienceLoops", "20", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_ambienceDebug, "cg_ambienceDebug", "0", CVAR_NONE );

	amb_loaded = qfalse;
	amb_numSounds = amb_numSets = amb_numInst = amb_numPts = 0;
	amb_lastTime = 0;
	amb_hour = -1.0f;
	amb_hourTime = -100000;
	amb_hasReverb = qfalse;
	amb_reverb[0] = 'x';	// differs from anything: the next call reaches the engine
	CG_Ambience_SetReverb( "" );

	COM_StripExtension( cgs.mapname, name, sizeof( name ) );
	Q_strcat( name, sizeof( name ), ".amb" );
	len = trap->FS_Open( name, &f, FS_READ );
	if ( !f ) {
		return;
	}
	if ( len <= 0 || !CG_Ambience_Api() ) {
		if ( len > 0 ) {
			trap->Print( "%s: this engine has no ambient sound imports; not played\n", name );
		}
		trap->FS_Close( f );
		return;
	}
	buf = (char *)malloc( len + 1 );
	if ( !buf ) {
		trap->FS_Close( f );
		return;
	}
	trap->FS_Read( buf, len, f );
	trap->FS_Close( f );
	buf[len] = 0;

	for ( line = buf; line && *line; line = next ) {
		next = strchr( line, '\n' );
		if ( next ) *next++ = 0;
		lineNum++;
		len = (int)strlen( line );
		if ( len && line[len - 1] == '\r' ) line[len - 1] = 0;
		if ( !CG_Ambience_Line( line ) ) {
			if ( bad++ < 5 ) {
				trap->Print( S_COLOR_YELLOW "%s line %i: not understood\n", name, lineNum );
			}
		}
	}
	free( buf );
	amb_loaded = (qboolean)( amb_numInst > 0 );
	trap->Print( "%s: %i sounds, %i sets, %i areas and points%s\n", name, amb_numSounds, amb_numSets, amb_numInst,
		bad ? va( ", %i lines not understood", bad ) : "" );
}

// the hour of the scene's clock (the renderer's r_sceneHour; -1 when there is none: every set plays); the map's
// misc_model_ghoul2 "hours" read it too
float CG_SceneHour( void ) {
	if ( cg.time - amb_hourTime > 1000 || cg.time < amb_hourTime ) {
		char v[32];
		trap->Cvar_VariableStringBuffer( "r_sceneHour", v, sizeof( v ) );
		amb_hour = v[0] ? (float)atof( v ) : -1.0f;
		amb_hourTime = cg.time;
	}
	return amb_hour;
}

static qboolean CG_Ambience_InHours( const ambSet_t *s, float hour ) {
	if ( hour < 0.0f || s->hourOn == s->hourOff ) {
		return qtrue;
	}
	if ( s->hourOn < s->hourOff ) {
		return (qboolean)( hour >= s->hourOn && hour < s->hourOff );
	}
	return (qboolean)( hour >= s->hourOn || hour < s->hourOff );	// across midnight
}

// the gain at distance d by the set's curve
static float CG_Ambience_Falloff( const ambSet_t *s, float d ) {
	const float x = d / s->reach;

	if ( x >= 1.0f ) {
		return 0.0f;
	}
	if ( s->numCurve >= 2 ) {
		int k;
		if ( x <= s->curveD[0] ) return s->curveG[0];
		for ( k = 1; k < s->numCurve; k++ ) {
			if ( x <= s->curveD[k] ) {
				const float t = ( x - s->curveD[k - 1] ) / AMB_MAX( s->curveD[k] - s->curveD[k - 1], 1e-4f );
				return s->curveG[k - 1] + t * ( s->curveG[k] - s->curveG[k - 1] );
			}
		}
		return s->curveG[s->numCurve - 1];
	}
	return ( 1.0f - x ) * ( 1.0f - x );
}

// the nearest point of an area or point to the eye (out), and whether the eye is inside it
static qboolean CG_Ambience_Nearest( const ambInst_t *in, const vec3_t eye, vec3_t out ) {
	qboolean inside = qfalse;
	float best = 1e30f;
	int i, j;

	if ( !in->numPts ) {
		VectorSet( out, in->mins[0], in->mins[1], in->zmin );
		return qfalse;
	}
	// inside the polygon (even-odd)?
	for ( i = 0, j = in->numPts - 1; i < in->numPts; j = i++ ) {
		const float *a = amb_pts[in->firstPt + i], *b = amb_pts[in->firstPt + j];
		if ( ( a[1] > eye[1] ) != ( b[1] > eye[1] ) &&
			eye[0] < ( b[0] - a[0] ) * ( eye[1] - a[1] ) / ( b[1] - a[1] ) + a[0] ) {
			inside = (qboolean)!inside;
		}
	}
	out[2] = Com_Clamp( in->zmin, in->zmax, eye[2] );
	if ( inside ) {
		out[0] = eye[0];
		out[1] = eye[1];
		return (qboolean)( eye[2] > in->zmin - AMB_INSIDE_BAND && eye[2] < in->zmax + AMB_INSIDE_BAND );
	}
	for ( i = 0, j = in->numPts - 1; i < in->numPts; j = i++ ) {
		const float *a = amb_pts[in->firstPt + j], *b = amb_pts[in->firstPt + i];
		const float ex = b[0] - a[0], ey = b[1] - a[1];
		const float len2 = ex * ex + ey * ey;
		float t = len2 > 0.0f ? ( ( eye[0] - a[0] ) * ex + ( eye[1] - a[1] ) * ey ) / len2 : 0.0f;
		float px, py, d2;
		t = Com_Clamp( 0.0f, 1.0f, t );
		px = a[0] + t * ex;
		py = a[1] + t * ey;
		d2 = ( px - eye[0] ) * ( px - eye[0] ) + ( py - eye[1] ) * ( py - eye[1] );
		if ( d2 < best ) {
			best = d2;
			out[0] = px;
			out[1] = py;
		}
	}
	return qfalse;
}

// a point in the source's direction inside the engine's full-volume radius, so the volume given is the volume heard
static void CG_Ambience_Proxy( const vec3_t eye, const vec3_t src, vec3_t out ) {
	vec3_t dir;
	float len;

	VectorSubtract( src, eye, dir );
	len = VectorNormalize( dir );
	VectorMA( eye, AMB_MIN( len, AMB_NEAR ), dir, out );
}

typedef struct {
	float		gain;
	vec3_t		pos;
	sfxHandle_t	sfx;
	int			set;
} ambLoop_t;

static int CG_Ambience_SortLoops( const void *a, const void *b ) {
	const float ga = ( (const ambLoop_t *)a )->gain, gb = ( (const ambLoop_t *)b )->gain;
	return ga < gb ? 1 : ga > gb ? -1 : 0;
}

static unsigned char CG_Ambience_Byte( float g ) {
	return (unsigned char)Com_Clamp( 0.0f, 255.0f, g * 255.0f + 0.5f );
}

void CG_Ambience_Frame( void ) {
	static ambLoop_t loops[AMB_MAX_SETS * 4];
	static float best[AMB_MAX_SETS];
	static vec3_t bestPos[AMB_MAX_SETS];
	static qboolean bestInside[AMB_MAX_SETS];
	const float *eye = cg.refdef.vieworg;
	const float volume = Com_Clamp( 0.0f, 16.0f, cg_ambienceVolume.value );
	float hour, dt;
	int i, numLoops = 0, maxLoops;

	if ( !amb_loaded || !cg_ambience.integer || volume <= 0.0f ) {
		if ( amb_hasReverb ) {
			CG_Ambience_SetReverb( "" );
		}
		return;
	}
	dt = amb_lastTime && cg.time > amb_lastTime ? AMB_MIN( ( cg.time - amb_lastTime ) * 0.001f, 0.25f ) : 0.0f;
	amb_lastTime = cg.time;
	hour = CG_SceneHour();

	// each set's nearest instance
	for ( i = 0; i < amb_numSets; i++ ) {
		best[i] = -1.0f;
	}
	for ( i = 0; i < amb_numInst; i++ ) {
		const ambInst_t *in = &amb_inst[i];
		const ambSet_t *s = &amb_sets[in->set];
		vec3_t at;
		qboolean inside;
		float d, g;

		if ( eye[0] < in->mins[0] - s->reach || eye[0] > in->maxs[0] + s->reach ||
			eye[1] < in->mins[1] - s->reach || eye[1] > in->maxs[1] + s->reach ) {
			continue;
		}
		inside = CG_Ambience_Nearest( in, eye, at );
		if ( ( s->flags & 1 ) && !inside ) {
			continue;	// an interior: heard only inside
		}
		d = inside ? 0.0f : Distance( eye, at );
		g = CG_Ambience_Falloff( s, d );
		if ( g > best[in->set] ) {
			best[in->set] = g;
			VectorCopy( at, bestPos[in->set] );
			bestInside[in->set] = inside;
		}
	}

	// the room reverb: the first set you are inside that names one
	if ( amb_hasReverb ) {
		const char *preset = "";
		for ( i = 0; i < amb_numSets; i++ ) {
			if ( amb_sets[i].reverb[0] && best[i] > 0.0f && bestInside[i] ) {
				preset = amb_sets[i].reverb;
				break;
			}
		}
		CG_Ambience_SetReverb( preset );
	}

	for ( i = 0; i < amb_numSets; i++ ) {
		ambSet_t *s = &amb_sets[i];
		const float want = CG_Ambience_InHours( s, hour ) ? 1.0f : 0.0f;
		float g;

		// the hours fade in and out over about three seconds
		if ( s->fade < 0.0f ) {
			s->fade = want;
		} else if ( s->fade < want ) {
			s->fade = AMB_MIN( want, s->fade + dt / 3.0f );
		} else if ( s->fade > want ) {
			s->fade = AMB_MAX( want, s->fade - dt / 3.0f );
		}
		if ( best[i] <= 0.0f || s->fade <= 0.0f ) {
			continue;
		}
		g = best[i] * s->gain * s->fade * volume;
		if ( s->kind == AMB_LOOP ) {
			ambLoop_t *l = &loops[numLoops++];
			l->gain = g;
			l->set = i;
			l->sfx = amb_sounds[s->sounds[0]].sfx;
			CG_Ambience_Proxy( eye, bestInside[i] ? eye : bestPos[i], l->pos );
		} else if ( s->kind == AMB_WALLA ) {
			// four channels round the listener: front left, front right, rear left, rear right
			static const float sideF[4] = { 1, 1, -1, -1 }, sideR[4] = { -1, 1, -1, 1 };
			int k;
			for ( k = 0; k < 4; k++ ) {
				ambLoop_t *l = &loops[numLoops++];
				l->gain = g;
				l->set = i;
				l->sfx = amb_sounds[s->sounds[k]].sfx;
				VectorMA( eye, sideF[k] * AMB_NEAR * 0.7f, cg.refdef.viewaxis[0], l->pos );
				VectorMA( l->pos, -sideR[k] * AMB_NEAR * 0.7f, cg.refdef.viewaxis[1], l->pos );	// axis[1] is left
			}
		} else if ( cg.time >= s->nextGrain ) {
			// a one-shot, somewhere in the area near you (or at the point), then its gap
			int k = Q_irand( 0, s->numSounds - 1 );
			vec3_t src, pos;
			float gg;
			if ( s->numSounds > 1 && k == s->lastGrain ) {
				k = ( k + 1 ) % s->numSounds;
			}
			s->lastGrain = k;
			VectorCopy( bestInside[i] ? eye : bestPos[i], src );
			if ( s->flags & 4 ) {	// round the listener (the game's listener-relative grains: up to ~17 m away)
				const float a = flrand( 0.0f, 2.0f * M_PI ), r = flrand( 3.0f, 17.0f ) * 37.5f;
				VectorCopy( eye, src );
				src[0] += cos( a ) * r;
				src[1] += sin( a ) * r;
				src[2] += flrand( 0.0f, 0.4f ) * r;
			} else if ( bestInside[i] ) {
				const float a = flrand( 0.0f, 2.0f * M_PI ), r = flrand( 0.2f, 0.6f ) * s->reach;
				src[0] += cos( a ) * r;
				src[1] += sin( a ) * r;
				src[2] += flrand( 0.0f, 0.3f ) * r;
			}
			gg = CG_Ambience_Falloff( s, Distance( eye, src ) ) * s->gain * s->fade * volume;
			gg *= 1.0f - flrand( 0.0f, Com_Clamp( 0.0f, 1.0f, s->volRand ) );
			CG_Ambience_Proxy( eye, src, pos );
			if ( gg > 0.004f ) {
				trap->ext.S_StartAmbientSound( pos, ENTITYNUM_WORLD, CG_Ambience_Byte( gg ), amb_sounds[s->sounds[k]].sfx );
			}
			// the gap runs from this one's end, or (flags 2, a trigger rate) from its start
			s->nextGrain = cg.time + ( ( s->flags & 2 ) ? 0 : amb_sounds[s->sounds[k]].lengthMs ) +
				Q_irand( s->gapMin, AMB_MAX( s->gapMin, s->gapMax ) );
			if ( cg_ambienceDebug.integer ) {
				trap->Print( "amb grain set %i sound %i gain %.2f\n", i, s->sounds[k], gg );
			}
		}
	}

	// the loudest loops only: the engine mixes 32 loops a frame, shared with the entities' own
	maxLoops = Com_Clampi( 1, 28, cg_ambienceLoops.integer );
	qsort( loops, numLoops, sizeof( loops[0] ), CG_Ambience_SortLoops );
	for ( i = 0; i < numLoops && i < maxLoops; i++ ) {
		if ( loops[i].gain > 0.004f ) {
			trap->ext.S_AddAmbientLoopingSound( loops[i].pos, CG_Ambience_Byte( loops[i].gain ), loops[i].sfx );
		}
	}
	if ( cg_ambienceDebug.integer > 1 ) {	// once a second: the loops played, loudest first (set:gain)
		static int lastPrint;
		if ( cg.time - lastPrint >= 1000 || cg.time < lastPrint ) {
			char list[512] = "";
			lastPrint = cg.time;
			for ( i = 0; i < numLoops && i < maxLoops && i < 12; i++ ) {
				Q_strcat( list, sizeof( list ), va( " %i:%.2f", loops[i].set, loops[i].gain ) );
			}
			trap->Print( "amb at %.0f %.0f %.0f hour %.2f: %i loops (of %i)%s\n", eye[0], eye[1], eye[2], hour,
				AMB_MIN( numLoops, maxLoops ), numLoops, list );
		}
	}
}
