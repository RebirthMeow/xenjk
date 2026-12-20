/*
===========================================================================
Copyright (C) 2026 xenjk contributors

This file is part of the OpenJK source code.

OpenJK is free software; you can redistribute it and/or modify it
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

// snd_al_rooms.cpp -- the maps' EAX room reverb, played through EFX on OpenAL Soft
//
// Stock JKA shipped EAX 4 room data for its maps (eagle/<map>.eal) and played it only on Creative hardware, through
// the closed 32-bit EaxMan.dll. tools/sound/make_rooms.py turns each .eal into sound/rooms/<map>.rooms once, offline:
// every room's EAX 4 reverb, the doorways ("apertures") between rooms, and the room id on a 32-unit grid. This file
// does at run time what the stock code did with EaxMan (UpdateEAXListener, UpdateEAXBuffer):
//
// - the listener's room and the two rooms whose doorways are nearest are rendered in three reverb slots, the
//   neighbours panned toward their doorway and the listener's room away from its nearest doorway;
// - each sound sends to the slot of the room it is in, 1000 mB quieter when that is not the listener's room
//   (EAX exclusion), or to the listener's room the same way when its own room is not rendered;
// - underwater, one underwater reverb and a low-pass on every sound (stock: EAX occlusion -3000 mB).
//
// Changes from stock: slots fade in and out over s_alRoomsFade instead of switching, and the announcer and global
// voice channels stay dry. Not carried over: EaxMan's per-sound obstruction and occlusion by walls, which change what
// players hear through cover (a rule). Maps without a .rooms file can take a reverb preset from
// their cgame ambience zones (S_AL_Rooms_SetZonePreset) or s_alRoomsPreset.

#include "snd_local.h"
#include "snd_al_rooms.h"
#include "snd_al_presets.h"

#include <map>
#include <vector>
#include <string>
#include <math.h>

extern int		s_UseOpenAL;
extern int		listener_number;
extern vec3_t	listener_origin;
extern vec3_t	s_entityPosition[MAX_GENTITIES];
extern int		s_numChannels;
extern channel_t s_channels[MAX_CHANNELS];

static cvar_t *s_alRooms;			// 1 room reverb on
static cvar_t *s_alRoomsPreset;		// a preset for maps without a .rooms file
static cvar_t *s_alRoomsFade;		// seconds for a slot to fade in or out
static cvar_t *s_alRoomsDebug;		// 1 prints room changes
static cvar_t *s_alHRTFSelf;		// 0: your own sounds skip HRTF (played down the middle, unfiltered)

#define NUM_SLOTS			3
#define EXCLUSION_GAIN		0.31623f	// -1000 mB: a sound outside the listener's room (stock EAX exclusion)
#define UNDERWATER_HF		0.03162f	// -3000 mB at high frequencies on the direct path (stock EAX occlusion)
#define UNDERWATER_SEND_HF	0.00887f	// the same, times stock's room ratio 1.37, on the reverb send

typedef struct {
	vec3_t	pos1, pos2, center;
} alAperture_t;

typedef struct {
	std::string						name;
	EFXEAXREVERBPROPERTIES			props;
	std::vector<alAperture_t>		apertures;
} alRoom_t;

static struct {
	qboolean		efx;			// EFX objects exist
	ALuint			slot[NUM_SLOTS];
	ALuint			effect[NUM_SLOTS];
	int				slotRoom[NUM_SLOTS];	// room rendered in each slot; -1 none, ROOM_UNDERWATER, ROOM_PRESET
	float			slotGain[NUM_SLOTS];
	ALuint			filterExclusion;		// send filter for sounds outside the listener's room
	ALuint			filterUnderwaterDirect;
	ALuint			filterUnderwaterSend;
	int				sends;

	// the map's rooms
	char			mapname[MAX_QPATH];
	std::vector<alRoom_t>	rooms;
	float			cell;
	vec3_t			gridMins;
	int				nx, ny, nz;
	std::vector<unsigned int>	runEnd;		// cell index after each run
	std::vector<signed char>	runRoom;

	// state
	int				listenerRoom;
	int				wanted[NUM_SLOTS];		// rooms to render: listener's, nearest neighbour, next
	vec3_t			listenerPos;
	matrix3_t		listenerAxis;
	qboolean		inWater;
	int				lastUpdateTime;
	int				zonePreset;			// index into alReverbPresets, -1 none
	int				cvarPreset;

	qboolean		captureForcesSoftware;
	qboolean		captureRestart;
	qboolean		spatializeExt;		// AL_SOFT_source_spatialize
	ALint			spatialize[MAX_CHANNELS];	// each source's AL_SOURCE_SPATIALIZE_SOFT as last set (-1 unknown)
} al = { };

static struct alZoneInit_s { alZoneInit_s() { al.zonePreset = -1; } } alZoneInit;

#define ROOM_UNDERWATER	1000
#define ROOM_PRESET		1001

void S_AL_RegisterCvars( void )
{
	s_alRooms = Cvar_Get( "s_alRooms", "1", CVAR_ARCHIVE, "OpenAL: the maps' room reverb (stock EAX room data, sound/rooms/<map>.rooms)" );
	s_alRoomsPreset = Cvar_Get( "s_alRoomsPreset", "", CVAR_ARCHIVE, "OpenAL: an EFX reverb preset (e.g. hangar, stonecorridor) for maps with no room data" );
	s_alRoomsFade = Cvar_Get( "s_alRoomsFade", "0.3", CVAR_ARCHIVE, "OpenAL: seconds for a room's reverb to fade in or out" );
	s_alRoomsDebug = Cvar_Get( "s_alRoomsDebug", "0", 0, "OpenAL: 1 prints the listener's room and neighbours when they change" );
	s_alHRTFSelf = Cvar_Get( "s_alHRTFSelf", "0", CVAR_ARCHIVE, "OpenAL with HRTF: 0 plays your own sounds (and the announcer) down the middle without the head filter, as the software mixer does; 1 filters them too" );
}

static int S_AL_FindPreset( const char *name )
{
	if ( !name || !name[0] ) {
		return -1;
	}
	for ( int i = 0; i < (int)ARRAY_LEN( alReverbPresets ); i++ ) {
		if ( !Q_stricmp( alReverbPresets[i].name, name ) ) {
			return i;
		}
	}
	return -1;
}

static float MbToGain( float mb )
{
	return powf( 10.0f, mb / 2000.0f );
}

static float Clampf( float v, float lo, float hi )
{
	return v < lo ? lo : ( v > hi ? hi : v );
}

// EAX 4 reverb (struct order, as eal_extract writes it) to EFX EAX reverb, as Creative's EFX-Util converted it
static void S_AL_ConvertEAX( const float *e, EFXEAXREVERBPROPERTIES *p )
{
	// e: 0 environment, 1 size, 2 diffusion, 3 room, 4 roomHF, 5 roomLF, 6 decay, 7 decayHF, 8 decayLF,
	// 9 reflections, 10 reflectionsDelay, 11-13 reflectionsPan, 14 reverb, 15 reverbDelay, 16-18 reverbPan,
	// 19 echoTime, 20 echoDepth, 21 modTime, 22 modDepth, 23 airAbsorptionHF, 24 HFref, 25 LFref, 26 roomRolloff,
	// 27 flags
	const float size = e[1];
	p->flDensity = size < 2.52f ? ( size * size * size ) / 16.0f : 1.0f;
	p->flDiffusion = e[2];
	p->flGain = MbToGain( e[3] );
	p->flGainHF = MbToGain( e[4] );
	p->flGainLF = MbToGain( e[5] );
	p->flDecayTime = e[6];
	p->flDecayHFRatio = e[7];
	p->flDecayLFRatio = e[8];
	p->flReflectionsGain = MbToGain( e[9] );
	p->flReflectionsDelay = e[10];
	p->flReflectionsPan[0] = e[11]; p->flReflectionsPan[1] = e[12]; p->flReflectionsPan[2] = e[13];
	p->flLateReverbGain = MbToGain( e[14] );
	p->flLateReverbDelay = e[15];
	p->flLateReverbPan[0] = e[16]; p->flLateReverbPan[1] = e[17]; p->flLateReverbPan[2] = e[18];
	p->flEchoTime = e[19];
	p->flEchoDepth = e[20];
	p->flModulationTime = e[21];
	p->flModulationDepth = e[22];
	p->flAirAbsorptionGainHF = 1.0f;	// stock forced EAX air absorption to 0 mB
	p->flHFReference = e[24];
	p->flLFReference = e[25];
	p->flRoomRolloffFactor = e[26];
	p->iDecayHFLimit = ( (unsigned)e[27] & 0x20 ) ? 1 : 0;	// EAXREVERBFLAGS_DECAYHFLIMIT
}

static void S_AL_LoadEffect( int s, const EFXEAXREVERBPROPERTIES *p, const float *pan )
{
	const ALuint fx = al.effect[s];
	alEffecti( fx, AL_EFFECT_TYPE, AL_EFFECT_EAXREVERB );
	alEffectf( fx, AL_EAXREVERB_DENSITY, Clampf( p->flDensity, AL_EAXREVERB_MIN_DENSITY, AL_EAXREVERB_MAX_DENSITY ) );
	alEffectf( fx, AL_EAXREVERB_DIFFUSION, Clampf( p->flDiffusion, AL_EAXREVERB_MIN_DIFFUSION, AL_EAXREVERB_MAX_DIFFUSION ) );
	alEffectf( fx, AL_EAXREVERB_GAIN, Clampf( p->flGain, AL_EAXREVERB_MIN_GAIN, AL_EAXREVERB_MAX_GAIN ) );
	alEffectf( fx, AL_EAXREVERB_GAINHF, Clampf( p->flGainHF, AL_EAXREVERB_MIN_GAINHF, AL_EAXREVERB_MAX_GAINHF ) );
	alEffectf( fx, AL_EAXREVERB_GAINLF, Clampf( p->flGainLF, AL_EAXREVERB_MIN_GAINLF, AL_EAXREVERB_MAX_GAINLF ) );
	alEffectf( fx, AL_EAXREVERB_DECAY_TIME, Clampf( p->flDecayTime, AL_EAXREVERB_MIN_DECAY_TIME, AL_EAXREVERB_MAX_DECAY_TIME ) );
	alEffectf( fx, AL_EAXREVERB_DECAY_HFRATIO, Clampf( p->flDecayHFRatio, AL_EAXREVERB_MIN_DECAY_HFRATIO, AL_EAXREVERB_MAX_DECAY_HFRATIO ) );
	alEffectf( fx, AL_EAXREVERB_DECAY_LFRATIO, Clampf( p->flDecayLFRatio, AL_EAXREVERB_MIN_DECAY_LFRATIO, AL_EAXREVERB_MAX_DECAY_LFRATIO ) );
	alEffectf( fx, AL_EAXREVERB_REFLECTIONS_GAIN, Clampf( p->flReflectionsGain, AL_EAXREVERB_MIN_REFLECTIONS_GAIN, AL_EAXREVERB_MAX_REFLECTIONS_GAIN ) );
	alEffectf( fx, AL_EAXREVERB_REFLECTIONS_DELAY, Clampf( p->flReflectionsDelay, AL_EAXREVERB_MIN_REFLECTIONS_DELAY, AL_EAXREVERB_MAX_REFLECTIONS_DELAY ) );
	alEffectf( fx, AL_EAXREVERB_LATE_REVERB_GAIN, Clampf( p->flLateReverbGain, AL_EAXREVERB_MIN_LATE_REVERB_GAIN, AL_EAXREVERB_MAX_LATE_REVERB_GAIN ) );
	alEffectf( fx, AL_EAXREVERB_LATE_REVERB_DELAY, Clampf( p->flLateReverbDelay, AL_EAXREVERB_MIN_LATE_REVERB_DELAY, AL_EAXREVERB_MAX_LATE_REVERB_DELAY ) );
	alEffectf( fx, AL_EAXREVERB_ECHO_TIME, Clampf( p->flEchoTime, AL_EAXREVERB_MIN_ECHO_TIME, AL_EAXREVERB_MAX_ECHO_TIME ) );
	alEffectf( fx, AL_EAXREVERB_ECHO_DEPTH, Clampf( p->flEchoDepth, AL_EAXREVERB_MIN_ECHO_DEPTH, AL_EAXREVERB_MAX_ECHO_DEPTH ) );
	alEffectf( fx, AL_EAXREVERB_MODULATION_TIME, Clampf( p->flModulationTime, AL_EAXREVERB_MIN_MODULATION_TIME, AL_EAXREVERB_MAX_MODULATION_TIME ) );
	alEffectf( fx, AL_EAXREVERB_MODULATION_DEPTH, Clampf( p->flModulationDepth, AL_EAXREVERB_MIN_MODULATION_DEPTH, AL_EAXREVERB_MAX_MODULATION_DEPTH ) );
	alEffectf( fx, AL_EAXREVERB_AIR_ABSORPTION_GAINHF, Clampf( p->flAirAbsorptionGainHF, AL_EAXREVERB_MIN_AIR_ABSORPTION_GAINHF, AL_EAXREVERB_MAX_AIR_ABSORPTION_GAINHF ) );
	alEffectf( fx, AL_EAXREVERB_HFREFERENCE, Clampf( p->flHFReference, AL_EAXREVERB_MIN_HFREFERENCE, AL_EAXREVERB_MAX_HFREFERENCE ) );
	alEffectf( fx, AL_EAXREVERB_LFREFERENCE, Clampf( p->flLFReference, AL_EAXREVERB_MIN_LFREFERENCE, AL_EAXREVERB_MAX_LFREFERENCE ) );
	alEffectf( fx, AL_EAXREVERB_ROOM_ROLLOFF_FACTOR, Clampf( p->flRoomRolloffFactor, AL_EAXREVERB_MIN_ROOM_ROLLOFF_FACTOR, AL_EAXREVERB_MAX_ROOM_ROLLOFF_FACTOR ) );
	alEffecti( fx, AL_EAXREVERB_DECAY_HFLIMIT, p->iDecayHFLimit ? AL_TRUE : AL_FALSE );
	alEffectfv( fx, AL_EAXREVERB_REFLECTIONS_PAN, pan ? pan : p->flReflectionsPan );
	alEffectfv( fx, AL_EAXREVERB_LATE_REVERB_PAN, pan ? pan : p->flLateReverbPan );
	alAuxiliaryEffectSloti( al.slot[s], AL_EFFECTSLOT_EFFECT, fx );
}

static void S_AL_SetPan( int s, const float *pan )
{
	alEffectfv( al.effect[s], AL_EAXREVERB_REFLECTIONS_PAN, pan );
	alEffectfv( al.effect[s], AL_EAXREVERB_LATE_REVERB_PAN, pan );
	alAuxiliaryEffectSloti( al.slot[s], AL_EFFECTSLOT_EFFECT, al.effect[s] );	// re-commit the changed effect
}

static void S_AL_FreeMap( void )
{
	al.rooms.clear();
	al.runEnd.clear();
	al.runRoom.clear();
	al.nx = al.ny = al.nz = 0;
	al.mapname[0] = 0;
	al.listenerRoom = -1;
}

void S_AL_Rooms_Init( void )
{
	al.spatializeExt = alIsExtensionPresent( "AL_SOFT_source_spatialize" ) ? qtrue : qfalse;
	for ( int c = 0; c < MAX_CHANNELS; c++ ) {
		al.spatialize[c] = -1;	// the sources are new
	}
	memset( al.slot, 0, sizeof( al.slot ) );
	memset( al.effect, 0, sizeof( al.effect ) );
	al.efx = qfalse;
	// al.zonePreset is the cgame's: it survives a sound restart, and the cgame clears it (or CL_ShutdownCGame does)
	al.cvarPreset = -1;
	for ( int s = 0; s < NUM_SLOTS; s++ ) {
		al.slotRoom[s] = -1;
		al.slotGain[s] = 0.0f;
		al.wanted[s] = -1;
	}
	al.listenerRoom = -1;
	al.inWater = qfalse;

	if ( !QAL_InitEFX() ) {
		Com_Printf( "OpenAL: no EFX, so no room reverb\n" );
		return;
	}
	ALCint sends = 0;
	alcGetIntegerv( alcGetContextsDevice( alcGetCurrentContext() ), ALC_MAX_AUXILIARY_SENDS, 1, &sends );
	al.sends = sends;
	if ( sends < 1 ) {
		Com_Printf( "OpenAL: no auxiliary sends, so no room reverb\n" );
		return;
	}
	alGetError();
	alGenAuxiliaryEffectSlots( NUM_SLOTS, al.slot );
	alGenEffects( NUM_SLOTS, al.effect );
	alGenFilters( 1, &al.filterExclusion );
	alGenFilters( 1, &al.filterUnderwaterDirect );
	alGenFilters( 1, &al.filterUnderwaterSend );
	if ( alGetError() != AL_NO_ERROR ) {
		Com_Printf( "OpenAL: cannot create reverb slots\n" );
		return;
	}
	for ( int s = 0; s < NUM_SLOTS; s++ ) {
		alEffecti( al.effect[s], AL_EFFECT_TYPE, AL_EFFECT_EAXREVERB );
		alAuxiliaryEffectSlotf( al.slot[s], AL_EFFECTSLOT_GAIN, 0.0f );
		alAuxiliaryEffectSloti( al.slot[s], AL_EFFECTSLOT_AUXILIARY_SEND_AUTO, AL_TRUE );
	}
	alFilteri( al.filterExclusion, AL_FILTER_TYPE, AL_FILTER_LOWPASS );
	alFilterf( al.filterExclusion, AL_LOWPASS_GAIN, EXCLUSION_GAIN );
	alFilterf( al.filterExclusion, AL_LOWPASS_GAINHF, 1.0f );
	alFilteri( al.filterUnderwaterDirect, AL_FILTER_TYPE, AL_FILTER_LOWPASS );
	alFilterf( al.filterUnderwaterDirect, AL_LOWPASS_GAIN, 1.0f );
	alFilterf( al.filterUnderwaterDirect, AL_LOWPASS_GAINHF, UNDERWATER_HF );
	alFilteri( al.filterUnderwaterSend, AL_FILTER_TYPE, AL_FILTER_LOWPASS );
	alFilterf( al.filterUnderwaterSend, AL_LOWPASS_GAIN, 1.0f );
	alFilterf( al.filterUnderwaterSend, AL_LOWPASS_GAINHF, UNDERWATER_SEND_HF );
	al.efx = qtrue;
	al.lastUpdateTime = Sys_Milliseconds();
}

void S_AL_Rooms_Shutdown( void )
{
	if ( al.efx ) {
		for ( int i = 1; i < s_numChannels; i++ ) {
			alSource3i( s_channels[i].alSource, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL );
			alSourcei( s_channels[i].alSource, AL_DIRECT_FILTER, AL_FILTER_NULL );
		}
		for ( int s = 0; s < NUM_SLOTS; s++ ) {
			alAuxiliaryEffectSloti( al.slot[s], AL_EFFECTSLOT_EFFECT, AL_EFFECT_NULL );
		}
		alDeleteAuxiliaryEffectSlots( NUM_SLOTS, al.slot );
		alDeleteEffects( NUM_SLOTS, al.effect );
		alDeleteFilters( 1, &al.filterExclusion );
		alDeleteFilters( 1, &al.filterUnderwaterDirect );
		alDeleteFilters( 1, &al.filterUnderwaterSend );
	}
	al.efx = qfalse;
	S_AL_FreeMap();
}

// ---- .rooms files ----------------------------------------------------------------------------------------------

static const char *NextLine( const char *p, char *line, int size )
{
	int n = 0;
	while ( *p && *p != '\n' ) {
		if ( n < size - 1 && *p != '\r' ) {
			line[n++] = *p;
		}
		p++;
	}
	line[n] = 0;
	return *p ? p + 1 : p;
}

// Limits on what a .rooms file may hold, well above what eal_extract writes for the stock maps (at most 128
// rooms, a few hundred doorway edges, under a million cell runs): a damaged or hostile file is refused instead of
// growing without bound while the map loads.
#define ROOMS_MAX_FILE		( 32 << 20 )	// bytes
#define ROOMS_MAX_RUNS		( 4 << 20 )		// count*room pairs in the cells block
#define ROOMS_MAX_SIDES		8192			// aperture lines

#define ROOMS_MAX_COORD		1.0e7f			// any position or cell size: far past any map, small enough to add and floor

static qboolean S_AL_Sane( float f )
{
	return (qboolean)( isfinite( f ) && fabsf( f ) <= ROOMS_MAX_COORD );
}

static qboolean S_AL_Sane3( const vec3_t v )
{
	return (qboolean)( S_AL_Sane( v[0] ) && S_AL_Sane( v[1] ) && S_AL_Sane( v[2] ) );
}

static qboolean S_AL_ParseRooms( const char *text )
{
	char line[1024];
	const char *p = text;
	std::vector<std::vector<alAperture_t> > pending;	// per aperture index: side a and b per room
	struct side_t { int index, room; char which; vec3_t pos; };
	std::vector<side_t> sides;
	qboolean haveGrid = qfalse, inCells = qfalse;
	size_t cellCount = 0, total = 0;

	while ( *p ) {
		p = NextLine( p, line, sizeof( line ) );
		const char *l = line;
		while ( *l == ' ' || *l == '\t' ) {
			l++;
		}
		if ( !*l || ( l[0] == '/' && l[1] == '/' ) ) {
			continue;
		}
		if ( inCells ) {
			if ( !Q_stricmpn( l, "end", 3 ) ) {
				inCells = qfalse;
				continue;
			}
			// count*value pairs
			const char *t = l;
			while ( *t ) {
				while ( *t == ' ' ) {
					t++;
				}
				if ( !*t ) {
					break;
				}
				unsigned long count = strtoul( t, (char **)&t, 10 );
				if ( *t != '*' ) {
					return qfalse;
				}
				t++;
				long room = strtol( t, (char **)&t, 10 );
				if ( count == 0 || room < -1 || room >= (long)al.rooms.size() || room > 127 ) {
					return qfalse;
				}
				if ( count > total - cellCount || al.runEnd.size() >= ROOMS_MAX_RUNS ) {
					return qfalse;
				}
				cellCount += count;
				al.runEnd.push_back( (unsigned int)cellCount );
				al.runRoom.push_back( (signed char)room );
			}
			continue;
		}
		if ( !Q_stricmpn( l, "rooms ", 6 ) ) {
			if ( atoi( l + 6 ) != 1 ) {
				return qfalse;
			}
		} else if ( !Q_stricmpn( l, "grid ", 5 ) ) {
			if ( sscanf( l + 5, "%f %f %f %f %d %d %d", &al.cell, &al.gridMins[0], &al.gridMins[1], &al.gridMins[2], &al.nx, &al.ny, &al.nz ) != 7
				|| !S_AL_Sane( al.cell ) || !S_AL_Sane3( al.gridMins ) || al.cell < 8.0f || al.nx <= 0 || al.ny <= 0 || al.nz <= 0 || (double)al.nx * al.ny * al.nz > 4.0e9 ) {
				return qfalse;
			}
			total = (size_t)al.nx * al.ny * al.nz;
			haveGrid = qtrue;
		} else if ( !Q_stricmpn( l, "room ", 5 ) ) {
			int id = -1, used = 0;
			if ( sscanf( l + 5, "%d%n", &id, &used ) != 1 || id != (int)al.rooms.size() || id > 127 ) {
				return qfalse;
			}
			const char *q = strchr( l, '"' ), *q2 = q ? strchr( q + 1, '"' ) : NULL;
			if ( !q || !q2 ) {
				return qfalse;
			}
			alRoom_t room;
			room.name.assign( q + 1, q2 - q - 1 );
			float e[28];
			const char *t = q2 + 1;
			for ( int k = 0; k < 28; k++ ) {
				char *end;
				e[k] = (float)strtod( t, &end );
				if ( end == t || !isfinite( e[k] ) ) {
					return qfalse;
				}
				t = end;
			}
			S_AL_ConvertEAX( e, &room.props );
			al.rooms.push_back( room );
		} else if ( !Q_stricmpn( l, "aperture ", 9 ) ) {
			side_t s;
			if ( sscanf( l + 9, "%d %c %d %f %f %f", &s.index, &s.which, &s.room, &s.pos[0], &s.pos[1], &s.pos[2] ) == 6 ) {
				if ( !S_AL_Sane3( s.pos ) || sides.size() >= ROOMS_MAX_SIDES ) {
					return qfalse;
				}
				sides.push_back( s );
			}
		} else if ( !Q_stricmp( l, "cells" ) ) {
			if ( !haveGrid ) {
				return qfalse;
			}
			inCells = qtrue;
		}
	}
	if ( !haveGrid || cellCount != total || al.rooms.empty() ) {
		return qfalse;
	}

	// Doorways, as stock's LoadEALFile paired them: in each room, ApertureNa and ApertureNb are the two edges of
	// one opening; its centre is their midpoint. The first b edge of each (room, index) pairs with every a edge.
	std::map<std::pair<int, int>, size_t> firstB;
	for ( size_t j = 0; j < sides.size(); j++ ) {
		if ( sides[j].which == 'b' ) {
			firstB.insert( std::make_pair( std::make_pair( sides[j].room, sides[j].index ), j ) );
		}
	}
	for ( size_t i = 0; i < sides.size(); i++ ) {
		if ( sides[i].which != 'a' || sides[i].room < 0 || sides[i].room >= (int)al.rooms.size() ) {
			continue;
		}
		const std::map<std::pair<int, int>, size_t>::const_iterator b = firstB.find( std::make_pair( sides[i].room, sides[i].index ) );
		if ( b != firstB.end() ) {
			const size_t j = b->second;
			alAperture_t a;
			VectorCopy( sides[i].pos, a.pos1 );
			VectorCopy( sides[j].pos, a.pos2 );
			VectorAdd( a.pos1, a.pos2, a.center );
			VectorScale( a.center, 0.5f, a.center );
			al.rooms[sides[i].room].apertures.push_back( a );
		}
	}
	return qtrue;
}

void S_AL_Rooms_LoadMap( const char *mapname )
{
	char name[MAX_QPATH], path[MAX_QPATH];

	S_AL_FreeMap();
	for ( int s = 0; s < NUM_SLOTS; s++ ) {
		al.slotRoom[s] = -1;
		al.wanted[s] = -1;
		al.slotGain[s] = 0.0f;
		if ( al.efx ) {
			alAuxiliaryEffectSlotf( al.slot[s], AL_EFFECTSLOT_GAIN, 0.0f );
		}
	}
	al.inWater = qfalse;
	if ( !mapname || !mapname[0] || !al.efx ) {
		return;
	}
	COM_StripExtension( mapname, name, sizeof( name ) );
	if ( !Q_stricmpn( name, "maps/", 5 ) ) {
		memmove( name, name + 5, strlen( name + 5 ) + 1 );
	}
	Com_sprintf( path, sizeof( path ), "sound/rooms/%s.rooms", name );

	if ( FS_ReadFile( path, NULL ) > ROOMS_MAX_FILE ) {	// the length alone, before reading it in
		Com_Printf( S_COLOR_YELLOW "OpenAL: %s is larger than %d MB; no room reverb\n", path, ROOMS_MAX_FILE >> 20 );
		return;
	}
	char *text = NULL;
	const int len = FS_ReadFile( path, (void **)&text );
	if ( len <= 0 || !text ) {
		Com_DPrintf( "OpenAL: no room data (%s)\n", path );
		return;
	}
	std::string copy( text, len );
	FS_FreeFile( text );
	if ( !S_AL_ParseRooms( copy.c_str() ) ) {
		Com_Printf( S_COLOR_YELLOW "OpenAL: %s is damaged; no room reverb\n", path );
		S_AL_FreeMap();
		return;
	}
	Q_strncpyz( al.mapname, name, sizeof( al.mapname ) );
	Com_Printf( "OpenAL: %d rooms from %s\n", (int)al.rooms.size(), path );
}

static int S_AL_RoomAt( const vec3_t pos )
{
	if ( al.runEnd.empty() ) {
		return -1;
	}
	const int x = (int)floorf( ( pos[0] - al.gridMins[0] ) / al.cell );
	const int y = (int)floorf( ( pos[1] - al.gridMins[1] ) / al.cell );
	const int z = (int)floorf( ( pos[2] - al.gridMins[2] ) / al.cell );
	if ( x < 0 || y < 0 || z < 0 || x >= al.nx || y >= al.ny || z >= al.nz ) {
		return -1;
	}
	const unsigned int index = ( (unsigned int)z * al.ny + y ) * al.nx + x;
	// first run whose end is past the index
	size_t lo = 0, hi = al.runEnd.size();
	while ( lo < hi ) {
		const size_t mid = ( lo + hi ) / 2;
		if ( al.runEnd[mid] <= index ) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	return lo < al.runRoom.size() ? al.runRoom[lo] : -1;
}

// ---- listener --------------------------------------------------------------------------------------------------

static int S_AL_SlotOf( int room )
{
	for ( int s = 0; s < NUM_SLOTS; s++ ) {
		if ( al.slotRoom[s] == room && room != -1 ) {
			return s;
		}
	}
	return -1;
}

static qboolean S_AL_IsWanted( int room )
{
	for ( int k = 0; k < NUM_SLOTS; k++ ) {
		if ( al.wanted[k] == room && room != -1 ) {
			return qtrue;
		}
	}
	return qfalse;
}

// Stock UpdateEAXListener's pan: from the listener toward a doorway centre, in the listener's horizontal plane
// (EAX space: x right, z forward), scaled by the angle the doorway subtends; negated for the listener's own room.
static void S_AL_DoorwayPan( const alAperture_t &a, qboolean own, float *pan )
{
	vec3_t d, p1, p2;
	VectorSubtract( a.center, al.listenerPos, d );
	pan[0] = -DotProduct( d, al.listenerAxis[1] );	// right
	pan[1] = 0.0f;
	pan[2] = DotProduct( d, al.listenerAxis[0] );	// forward
	const float len = sqrtf( pan[0] * pan[0] + pan[2] * pan[2] );
	if ( len < 1.0f ) {
		pan[0] = pan[1] = pan[2] = 0.0f;
		return;
	}
	pan[0] /= len;
	pan[2] /= len;
	VectorSubtract( a.pos1, al.listenerPos, p1 );
	VectorSubtract( a.pos2, al.listenerPos, p2 );
	VectorNormalize( p1 );
	VectorNormalize( p2 );
	const float gamma = acosf( Clampf( DotProduct( p1, p2 ), -1.0f, 1.0f ) );
	float mag = gamma > 0.0001f ? ( 2.0f * sinf( gamma / 2.0f ) ) / gamma : 1.0f;
	if ( own ) {
		mag = -( 1.0f - mag );
	}
	pan[0] *= mag;
	pan[2] *= mag;
}

static void S_AL_ChooseRooms( int *nearestAperture )
{
	// the listener's room, then the two other rooms with the nearest doorway (stock ReverbData[2], [0], [1])
	float best[2] = { 1e30f, 1e30f };
	int bestRoom[2] = { -1, -1 }, bestAp[2] = { -1, -1 };
	for ( int r = 0; r < (int)al.rooms.size(); r++ ) {
		if ( r == al.listenerRoom ) {
			continue;
		}
		const std::vector<alAperture_t> &ap = al.rooms[r].apertures;
		float d = 1e30f;
		int k = -1;
		for ( size_t j = 0; j < ap.size(); j++ ) {
			const float dj = Distance( ap[j].center, al.listenerPos );
			if ( dj < d ) {
				d = dj;
				k = (int)j;
			}
		}
		if ( k < 0 ) {
			continue;
		}
		if ( d < best[0] ) {
			best[1] = best[0]; bestRoom[1] = bestRoom[0]; bestAp[1] = bestAp[0];
			best[0] = d; bestRoom[0] = r; bestAp[0] = k;
		} else if ( d < best[1] ) {
			best[1] = d; bestRoom[1] = r; bestAp[1] = k;
		}
	}
	al.wanted[0] = al.listenerRoom;
	al.wanted[1] = bestRoom[0];
	al.wanted[2] = bestRoom[1];
	nearestAperture[1] = bestAp[0];
	nearestAperture[2] = bestAp[1];
}

void S_AL_Rooms_UpdateListener( const vec3_t head, matrix3_t axis, int inwater )
{
	if ( !al.efx || !s_UseOpenAL ) {
		return;
	}
	VectorCopy( head, al.listenerPos );
	AxisCopy( axis, al.listenerAxis );

	const int now = Sys_Milliseconds();
	const float dt = Q_min( Q_max( ( now - al.lastUpdateTime ) / 1000.0f, 0.0f ), 0.25f );
	al.lastUpdateTime = now;

	const qboolean on = (qboolean)( s_alRooms->integer != 0 );
	const qboolean water = (qboolean)( on && inwater );
	al.cvarPreset = S_AL_FindPreset( s_alRoomsPreset->string );

	int nearest[3] = { -1, -1, -1 };
	if ( water ) {
		al.wanted[0] = ROOM_UNDERWATER;
		al.wanted[1] = al.wanted[2] = -1;
	} else if ( on && !al.rooms.empty() ) {
		const int room = S_AL_RoomAt( head );
		if ( room >= 0 ) {
			al.listenerRoom = room;	// outside every room: keep the last one, as stock did
		}
		const int oldWanted[3] = { al.wanted[0], al.wanted[1], al.wanted[2] };
		if ( al.listenerRoom >= 0 ) {
			S_AL_ChooseRooms( nearest );
		}
		if ( s_alRoomsDebug->integer && memcmp( oldWanted, al.wanted, sizeof( oldWanted ) ) ) {
			Com_Printf( "OpenAL rooms: in %s, near %s, %s\n",
				al.wanted[0] >= 0 ? al.rooms[al.wanted[0]].name.c_str() : "-",
				al.wanted[1] >= 0 ? al.rooms[al.wanted[1]].name.c_str() : "-",
				al.wanted[2] >= 0 ? al.rooms[al.wanted[2]].name.c_str() : "-" );
		}
	} else if ( on && ( al.zonePreset >= 0 || al.cvarPreset >= 0 ) ) {
		al.wanted[0] = ROOM_PRESET;
		al.wanted[1] = al.wanted[2] = -1;
	} else {
		al.wanted[0] = al.wanted[1] = al.wanted[2] = -1;
	}

	if ( water != al.inWater ) {
		al.inWater = water;
		for ( int i = 1; i < s_numChannels; i++ ) {
			alSourcei( s_channels[i].alSource, AL_DIRECT_FILTER, water ? al.filterUnderwaterDirect : AL_FILTER_NULL );
		}
	}

	// fade out slots whose room is no longer wanted; reuse a slot once silent
	const float fade = s_alRoomsFade->value > 0.01f ? s_alRoomsFade->value : 0.01f;
	const float step = dt / fade;
	for ( int s = 0; s < NUM_SLOTS; s++ ) {
		const qboolean want = S_AL_IsWanted( al.slotRoom[s] );
		float g = al.slotGain[s];
		g = want ? Q_min( g + step, 1.0f ) : Q_max( g - step, 0.0f );
		if ( g != al.slotGain[s] ) {
			al.slotGain[s] = g;
			alAuxiliaryEffectSlotf( al.slot[s], AL_EFFECTSLOT_GAIN, g );
		}
		if ( !want && g <= 0.0f ) {
			al.slotRoom[s] = -1;
		}
	}
	// load wanted rooms into free slots
	for ( int k = 0; k < NUM_SLOTS; k++ ) {
		const int room = al.wanted[k];
		if ( room == -1 || S_AL_SlotOf( room ) >= 0 ) {
			continue;
		}
		for ( int s = 0; s < NUM_SLOTS; s++ ) {
			if ( al.slotRoom[s] == -1 ) {
				const EFXEAXREVERBPROPERTIES *p;
				if ( room == ROOM_UNDERWATER ) {
					p = &alReverbPresets[S_AL_FindPreset( "underwater" )].props;
				} else if ( room == ROOM_PRESET ) {
					p = &alReverbPresets[al.zonePreset >= 0 ? al.zonePreset : al.cvarPreset].props;
				} else {
					p = &al.rooms[room].props;
				}
				S_AL_LoadEffect( s, p, NULL );
				al.slotRoom[s] = room;
				break;
			}
		}
	}
	// pans: neighbours toward their nearest doorway, the listener's own room away from its nearest doorway
	for ( int k = 0; k < NUM_SLOTS; k++ ) {
		const int room = al.wanted[k];
		const int s = S_AL_SlotOf( room );
		if ( s < 0 || room < 0 || room >= (int)al.rooms.size() ) {
			continue;
		}
		const std::vector<alAperture_t> &ap = al.rooms[room].apertures;
		int a = nearest[k];
		if ( k == 0 ) {
			float bestD = 1e30f;
			for ( size_t j = 0; j < ap.size(); j++ ) {
				const float d = Distance( ap[j].center, al.listenerPos );
				if ( d < bestD ) {
					bestD = d;
					a = (int)j;
				}
			}
		}
		if ( a < 0 || a >= (int)ap.size() ) {
			continue;
		}
		float pan[3];
		S_AL_DoorwayPan( ap[a], (qboolean)( k == 0 ), pan );
		S_AL_SetPan( s, pan );
	}
}

// ---- sources ---------------------------------------------------------------------------------------------------

// Your own sounds sit at or next to the listener, where the HRTF head filter only colours them (thin, hollow
// centre). Non-spatialized, a mono source plays equally in both ears, unfiltered, as the software mixer plays
// them; gain and distance still apply. Everything else keeps HRTF. Ownership is the channel's entity against
// the listener's (the followed player in spectator and demos), so this is rechecked every frame for every playing
// channel (S_Respatialize) as well as when a channel starts or is reused: following someone else, or a loop
// moving to another entity, changes it. Ambient loops belong to no entity (ENTITYNUM_NONE).
void S_AL_Rooms_UpdateSpatialize( channel_t *ch )
{
	if ( !al.spatializeExt || !s_UseOpenAL || !ch || ch == s_channels ) {
		return;
	}
	const qboolean own = (qboolean)( ch->entchannel == CHAN_ANNOUNCER || ch->entchannel == CHAN_VOICE_GLOBAL
		|| ch->entnum == listener_number || ( ch->bLooping && ch->fixed_origin ) );
	const ALint want = ( own && !s_alHRTFSelf->integer ) ? AL_FALSE : AL_AUTO_SOFT;
	const int c = (int)( ch - s_channels );
	if ( c < 0 || c >= MAX_CHANNELS ) {
		return;
	}
	if ( al.spatialize[c] != want ) {
		alSourcei( ch->alSource, AL_SOURCE_SPATIALIZE_SOFT, want );
		al.spatialize[c] = want;
	}
}

void S_AL_Rooms_UpdateSource( channel_t *ch )
{
	if ( !s_UseOpenAL || !ch || ch == s_channels ) {
		return;
	}
	S_AL_Rooms_UpdateSpatialize( ch );
	if ( !al.efx ) {
		return;
	}
	const ALuint source = ch->alSource;
	int slot = -1;
	ALuint filter = AL_FILTER_NULL;

	if ( ch->entchannel == CHAN_ANNOUNCER || ch->entchannel == CHAN_VOICE_GLOBAL ) {
		slot = -1;	// announcer and global voices stay dry
	} else if ( al.inWater ) {
		slot = S_AL_SlotOf( ROOM_UNDERWATER );
		filter = al.filterUnderwaterSend;
	} else if ( al.wanted[0] == ROOM_PRESET ) {
		slot = S_AL_SlotOf( ROOM_PRESET );
	} else if ( al.listenerRoom >= 0 ) {
		vec3_t pos;
		if ( ch->bLooping ) {
			if ( ch->fixed_origin ) {
				VectorCopy( listener_origin, pos );	// stock's looping channels: fixed_origin means relative
			} else {
				VectorCopy( ch->origin, pos );
			}
		} else if ( ch->fixed_origin ) {
			VectorCopy( ch->origin, pos );
		} else if ( ch->entnum == listener_number ) {
			VectorCopy( listener_origin, pos );
		} else if ( ch->entnum >= 0 && ch->entnum < MAX_GENTITIES ) {
			VectorCopy( s_entityPosition[ch->entnum], pos );
		} else {
			VectorCopy( listener_origin, pos );
		}
		const int room = S_AL_RoomAt( pos );
		slot = room >= 0 ? S_AL_SlotOf( room ) : -1;
		if ( slot < 0 || room != al.listenerRoom ) {
			filter = al.filterExclusion;
		}
		if ( slot < 0 ) {
			slot = S_AL_SlotOf( al.listenerRoom );
		}
	}

	alSource3i( source, AL_AUXILIARY_SEND_FILTER, slot >= 0 ? (ALint)al.slot[slot] : AL_EFFECTSLOT_NULL, 0, (ALint)filter );
	ch->lSlotID = slot;
	alSourcei( source, AL_DIRECT_FILTER, al.inWater ? al.filterUnderwaterDirect : AL_FILTER_NULL );
}

void S_AL_Rooms_SetZonePreset( const char *preset )
{
	const int idx = S_AL_FindPreset( preset );
	if ( idx == al.zonePreset ) {
		return;
	}
	al.zonePreset = idx;
	if ( preset && preset[0] && al.zonePreset < 0 ) {
		Com_DPrintf( "OpenAL: no reverb preset \"%s\"\n", preset );
	}
	// a different preset reloads the slot
	for ( int s = 0; s < NUM_SLOTS; s++ ) {
		if ( al.slotRoom[s] == ROOM_PRESET && al.efx ) {
			const int use = al.zonePreset >= 0 ? al.zonePreset : al.cvarPreset;
			if ( use >= 0 ) {
				S_AL_LoadEffect( s, &alReverbPresets[use].props, NULL );
			}
		}
	}
}

// ---- info and capture ------------------------------------------------------------------------------------------

void S_AL_SoundInfo( void )
{
	ALCdevice *device = alcGetContextsDevice( alcGetCurrentContext() );
	Com_Printf( "OpenAL %s, %s\n", alGetString( AL_VERSION ), alGetString( AL_RENDERER ) );
	Com_Printf( "device: %s\n", alcGetString( device, ALC_ALL_DEVICES_SPECIFIER ) );
	ALCint hrtf = 0, freq = 0;
	if ( alcIsExtensionPresent( device, "ALC_SOFT_HRTF" ) ) {
		alcGetIntegerv( device, ALC_HRTF_SOFT, 1, &hrtf );
	}
	alcGetIntegerv( device, ALC_FREQUENCY, 1, &freq );
	Com_Printf( "%d Hz, HRTF %s, %d sources, %d auxiliary sends\n", freq, hrtf ? "on" : "off", s_numChannels, al.sends );
	if ( !al.efx ) {
		Com_Printf( "room reverb: unavailable (no EFX)\n" );
	} else if ( !al.rooms.empty() ) {
		Com_Printf( "room reverb: %d rooms (%s), listener in %s\n", (int)al.rooms.size(), al.mapname,
			al.listenerRoom >= 0 ? al.rooms[al.listenerRoom].name.c_str() : "none" );
	} else {
		const int idx = al.zonePreset >= 0 ? al.zonePreset : al.cvarPreset;
		Com_Printf( "room reverb: no room data; preset %s\n", idx >= 0 ? alReverbPresets[idx].name : "none" );
	}
	Com_Printf( "underwater: %s\n", al.inWater ? "yes" : "no" );
}

qboolean S_AL_CaptureForcesSoftware( void )
{
	return al.captureForcesSoftware;
}

void CL_Snd_Restart_f( void );

void S_AL_CaptureBegin( void )
{
	if ( s_UseOpenAL && !al.captureForcesSoftware ) {
		Com_Printf( "Recording: switching sound to the software mixer, which writes the video's sound\n" );
		al.captureForcesSoftware = qtrue;
		al.captureRestart = qtrue;
		CL_Snd_Restart_f();
	}
}

void S_AL_CaptureEnd( void )
{
	if ( al.captureRestart ) {
		al.captureForcesSoftware = qfalse;
		al.captureRestart = qfalse;
		Com_Printf( "Recording ended: sound back to OpenAL\n" );
		CL_Snd_Restart_f();
	}
}
