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

// cg_crowd.c -- a map's townsfolk as a schedule of spots and a small pool of live characters, as open-world crowds
// are run: every spot stays data; the nearest on-duty spots within cg_crowdSpawnDist get a character, at most
// cg_crowdMax at once, made where the view does not reach (cg_crowdHidden), and given back past cg_crowdDespawnDist.
// Characters are Ghoul2 instances kept per look and reused, so a spot that comes into range costs no model load.
// (The Witcher 3's Beauclair: a pool of 75-160 out of thousands of action points, spawned out of view, stub to NPC at
// 60 m and back at 80 m; Cyberpunk's crowd the same shape: research in .codex-research/crowds-20261126/.)
//
// maps/<map>.crowd, a text file (# comments):
//   look <name> <model.glm> <skin|-> <scale> [<root bone> [<yaw offset> [<lift>]]]   (model_root, 0 and 0 when left
//       out); lift raises the look's own clips (not its jobs) off the spot: the stock JKA frames stand with the feet 24
//       under the origin, the W3 frames on it
//   clips <look name> first last [first last ...]      the frames of the loops a character of that look plays in turn
//   spot <look name> <x> <y> <z> <yaw> <hour on> <hour off>   (on == off: all day; wraps past midnight)
//   flock <look name> <min x y z> <max x y z> <birds> <speed>   birds flying in groups inside the box while the eye is
//       within cg_crowdFlockDist of it (W3's flying critter lairs: a flight volume, an activation box, a species);
//       the look's first clip is the wing beat, its second the glide
//   job <look name> <job name> [start <clip>] [stop <clip>] loop <clip> [times <n>] [loop <clip> ...] [prop <name> ...]
//       clip = first last(exclusive) x y yaw: its frames and the actor's move over it (W3's motion extraction: x, y in
//       the actor's own axes at the clip's start, yaw degrees), made when the clip ends; times: the loop before it plays
//       n times in a row (a W3 job tree node's iterations). Frames must stay under 100000: G2API_SetBoneAnim refuses
//       any past that (the character shows the GLA's frame 0).
//       A W3 job tree's clips on one look: a character on a spot of that job plays its loops in W3's order (repeats
//       kept) from a random one, already at work (as W3 spawns at an action point: the start's move made), and its stop
//       after the loop it is in when it goes off duty in view; with cg_crowdDebug 3 it plays start, the loops and stop
//       in turn from the spot (a lineup to check them by)
//   prop <name> <model.md3> <bolt> <x y z> <axis 0 xyz> <axis 1 xyz> <axis 2 xyz>   an item a job holds, on the bolt
//       (a bone or a *tag surface) at that offset with those axes, both in the bolt's frame, shown through the loops (in a start from half way, in a stop until half way: the W3 item
//       events are not converted)
//   a spot line may end in a job name: that job's clips for the spot's look, else the look's clips

#include "cg_local.h"
#include "ghoul2/G2.h"

qboolean CG_CullPointAndRadius( const vec3_t pt, float radius );

#define CROWD_MAX_LOOKS		32
#define CROWD_MAX_CLIPS		24
#define CROWD_MAX_SPOTS		16384
#define CROWD_MAX_LIVE		512		// characters at once (cg_crowdMax is clamped to it)
#define CROWD_MAX_INST		1024	// Ghoul2 instances made over the map's life (live plus pooled)
#define CROWD_MAX_FLOCKS	64
#define CROWD_MAX_BIRDS		384		// flying at once
#define CROWD_FLOCK_GROUPS	6
#define CROWD_FILE_MAX		( 2 * 1024 * 1024 )
#define CROWD_TICK_MS		200		// how often the spots are chosen
#define CROWD_MAX_JOBS		2048
#define CROWD_JOB_LOOPS		48
#define CROWD_JOB_PROPS		2
#define CROWD_MAX_PROPS		128
#define CROWD_INST_BOLTS	4
#define CROWD_G2_FRAMES		100000	// G2API_SetBoneAnim plays frames under this only (G2_API.cpp)
#define CROWD_ROOM			20.0f	// two people stand at least this far apart (~0.5 m)
#define CROWD_GROUND_UP		12.0f	// a spot finds its floor this far above W3's height
#define CROWD_GROUND_DOWN	64.0f	// and this far under it

typedef struct {
	char		name[32];
	char		model[MAX_QPATH];
	qhandle_t	skin;
	float		scale;
	char		root[32];	// the bone the clips are set on
	float		yawOfs;		// added to every facing: a model built facing another way than +X
	float		lift;		// the look's own clips stand this far above the spot (stock JKA frames: 24)
	int			numClips;
	int			clipFirst[CROWD_MAX_CLIPS], clipLast[CROWD_MAX_CLIPS];
} crowdLook_t;

typedef struct {
	char		name[32];
	qhandle_t	model;
	char		bone[32];
	vec3_t		ofs, axis[3];
} crowdProp_t;

typedef struct {
	char		name[48];
	short		look;
	short		numLoops, numProps;
	short		props[CROWD_JOB_PROPS];
	int			startFirst, startLast, stopFirst, stopLast;		// last 0: none
	int			loopFirst[CROWD_JOB_LOOPS], loopLast[CROWD_JOB_LOOPS];
	int			loopTimes[CROWD_JOB_LOOPS];		// plays in a row (1 when not given)
	float		startMove[3], stopMove[3], loopMove[CROWD_JOB_LOOPS][3];
} crowdJob_t;

typedef struct {
	vec3_t		org;
	float		yaw;
	float		hourOn, hourOff;
	short		look;
	short		job;		// -1: the look's clips
	short		live;		// index + 1 into crowd.live, 0 when nobody stands here
	qboolean	grounded;	// org[2] put on this map's floor (Crowd_Ground)
	qboolean	air;		// no floor under it on this map (Crowd_Ground): nobody stands here
} crowdSpot_t;

typedef struct {
	void		*ghoul2;
	short		look;
	qboolean	inUse;
	const char	*boltBone[CROWD_INST_BOLTS];
	int			bolt[CROWD_INST_BOLTS];
} crowdInst_t;

enum { CROWD_PHASE_START, CROWD_PHASE_LOOP, CROWD_PHASE_STOP, CROWD_PHASE_DONE };

typedef struct {
	int			spot;		// -1: free
	int			inst;
	int			clip, clipStart, clipEnd;
	int			rep;		// a job loop's play in its run of loopTimes
	vec2_t		moved;		// the job's root motion so far, from the spot
	float		turned;
	int			phase;		// a job's: CROWD_PHASE_*
	float		speed;
	qboolean	far;		// drawn at the model's lowest detail level (cg_crowdLodDist)
} crowdLive_t;

typedef struct {
	vec3_t		mins, maxs;
	short		look;
	short		numBirds;
	float		speed;		// units a second
	qboolean	active;
	vec3_t		groupPos[CROWD_FLOCK_GROUPS], groupDir[CROWD_FLOCK_GROUPS], groupGoal[CROWD_FLOCK_GROUPS];
	int			numGroups;
} crowdFlock_t;

typedef struct {
	int			flock;		// -1: free
	int			inst;
	int			group;
	vec3_t		pos, vel, offset;
	float		yaw, roll, scale, speed;
	qboolean	flapping;
	int			stateEnd;	// the beat or glide lasts at least until then
} crowdBird_t;

static struct {
	qboolean		loaded;
	int				numLooks, numSpots, numInst, numLive, numJobs, numProps;
	crowdJob_t		jobs[CROWD_MAX_JOBS];
	crowdProp_t		props[CROWD_MAX_PROPS];
	crowdLook_t		looks[CROWD_MAX_LOOKS];
	crowdSpot_t		spots[CROWD_MAX_SPOTS];
	crowdInst_t		inst[CROWD_MAX_INST];
	crowdLive_t		live[CROWD_MAX_LIVE];
	int				numFlocks, numBirds, lastBirdTime;
	crowdFlock_t	flocks[CROWD_MAX_FLOCKS];
	crowdBird_t		birds[CROWD_MAX_BIRDS];
	int				nextTick, nextReport;
	vec3_t			lastEye;
	qboolean		haveEye;
	int				spawned, despawned, made;		// since the last report
	int				drawn;
} crowd;

static char crowdText[CROWD_FILE_MAX + 1];

static vmCvar_t	cg_crowd;				// 0: nobody
static vmCvar_t	cg_crowdMax;			// characters at once (The Witcher 3's default Background Characters: 100)
static vmCvar_t	cg_crowdSpawnDist;		// a spot this near gets a character: 2250 = 60 m at 37.5 units a metre
static vmCvar_t	cg_crowdDespawnDist;	// a character this far goes back to the pool: 3000 = 80 m
static vmCvar_t	cg_crowdHidden;			// 1: made and given back only out of view
static vmCvar_t	cg_crowdLightUp;		// a character's light sample this far over its feet (0: at them; a player's is 24)
static vmCvar_t	cg_crowdDebug;			// 1: counts once a second; 2: by look; 3: jobs in lineup; 4: near characters' frames; 5: prop bolts; 6: the view rides with a bird; 7: every spot finds its floor once, the ones over open air listed
static vmCvar_t	cg_crowdFlocks;			// 0: no birds
static vmCvar_t	cg_crowdFlockDist;		// a flock flies while the eye is this near its box: 2800 = 75 m (W3's 150 m box)
static vmCvar_t	cg_crowdLodDist;		// a character this far draws its model's lowest LOD (RF_G2MINLOD); 0: the renderer's rule

static void Crowd_RegisterCvars( void ) {
	trap->Cvar_Register( &cg_crowd, "cg_crowd", "1", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_crowdMax, "cg_crowdMax", "100", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_crowdSpawnDist, "cg_crowdSpawnDist", "2250", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_crowdDespawnDist, "cg_crowdDespawnDist", "3000", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_crowdHidden, "cg_crowdHidden", "1", CVAR_NONE );
	trap->Cvar_Register( &cg_crowdLightUp, "cg_crowdLightUp", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_crowdDebug, "cg_crowdDebug", "0", CVAR_NONE );
	trap->Cvar_Register( &cg_crowdFlocks, "cg_crowdFlocks", "1", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_crowdFlockDist, "cg_crowdFlockDist", "2800", CVAR_ARCHIVE );
	trap->Cvar_Register( &cg_crowdLodDist, "cg_crowdLodDist", "400", CVAR_ARCHIVE );
}

static void Crowd_UpdateCvars( void ) {
	trap->Cvar_Update( &cg_crowd );
	trap->Cvar_Update( &cg_crowdMax );
	trap->Cvar_Update( &cg_crowdSpawnDist );
	trap->Cvar_Update( &cg_crowdDespawnDist );
	trap->Cvar_Update( &cg_crowdHidden );
	trap->Cvar_Update( &cg_crowdLightUp );
	trap->Cvar_Update( &cg_crowdDebug );
	trap->Cvar_Update( &cg_crowdFlocks );
	trap->Cvar_Update( &cg_crowdFlockDist );
	trap->Cvar_Update( &cg_crowdLodDist );
}

static int Crowd_FindLook( const char *name ) {
	int i;

	for ( i = 0; i < crowd.numLooks; i++ ) {
		if ( !Q_stricmp( crowd.looks[i].name, name ) ) {
			return i;
		}
	}
	return -1;
}

static int Crowd_FindJob( int look, const char *name ) {
	int i;

	for ( i = 0; i < crowd.numJobs; i++ ) {
		if ( crowd.jobs[i].look == look && !Q_stricmp( crowd.jobs[i].name, name ) ) {
			return i;
		}
	}
	return -1;
}

static int Crowd_FindProp( const char *name ) {
	int i;

	for ( i = 0; i < crowd.numProps; i++ ) {
		if ( !Q_stricmp( crowd.props[i].name, name ) ) {
			return i;
		}
	}
	return -1;
}

// a job line after "job <look> <name>": start/stop/loop frame pairs and prop names
static qboolean Crowd_ParseJob( crowdJob_t *J, const char *s ) {
	char		word[48];
	int			n, a, b;
	vec3_t		mv;
	qboolean	past = qfalse;

	while ( sscanf( s, "%47s%n", word, &n ) == 1 ) {
		s += n;
		if ( !Q_stricmp( word, "prop" ) ) {
			int pr;

			if ( sscanf( s, "%47s%n", word, &n ) != 1 || ( pr = Crowd_FindProp( word ) ) < 0 ) {
				return qfalse;
			}
			s += n;
			if ( J->numProps < CROWD_JOB_PROPS ) {
				J->props[J->numProps++] = (short)pr;
			}
			continue;
		}
		if ( !Q_stricmp( word, "times" ) ) {
			if ( sscanf( s, "%d%n", &a, &n ) != 1 || a < 1 || !J->numLoops ) {
				return qfalse;
			}
			s += n;
			J->loopTimes[J->numLoops - 1] = a;
			continue;
		}
		if ( sscanf( s, "%d %d %f %f %f%n", &a, &b, &mv[0], &mv[1], &mv[2], &n ) != 5 || b <= a ) {
			return qfalse;
		}
		if ( b >= CROWD_G2_FRAMES && !past ) {
			trap->Print( S_COLOR_YELLOW "WARNING: crowd job %s: frames %d-%d past %d, which Ghoul2 refuses\n", J->name, a, b,
				CROWD_G2_FRAMES - 1 );
			past = qtrue;
		}
		s += n;
		if ( !Q_stricmp( word, "start" ) ) {
			J->startFirst = a;
			J->startLast = b;
			VectorCopy( mv, J->startMove );
		} else if ( !Q_stricmp( word, "stop" ) ) {
			J->stopFirst = a;
			J->stopLast = b;
			VectorCopy( mv, J->stopMove );
		} else if ( !Q_stricmp( word, "loop" ) ) {
			if ( J->numLoops < CROWD_JOB_LOOPS ) {
				J->loopFirst[J->numLoops] = a;
				J->loopLast[J->numLoops] = b;
				J->loopTimes[J->numLoops] = 1;
				VectorCopy( mv, J->loopMove[J->numLoops] );
				J->numLoops++;
			}
		} else {
			return qfalse;
		}
	}
	return J->numLoops > 0 ? qtrue : qfalse;
}

static qboolean Crowd_OnDuty( const crowdSpot_t *s, float hour ) {
	if ( s->hourOn == s->hourOff || hour < 0.0f ) {
		return qtrue;
	}
	if ( s->hourOn < s->hourOff ) {
		return ( hour >= s->hourOn && hour < s->hourOff ) ? qtrue : qfalse;
	}
	return ( hour >= s->hourOn || hour < s->hourOff ) ? qtrue : qfalse;
}

// from CG_Init after the map's entities: maps/<map>.crowd, when there is one
void CG_Crowd_Load( void ) {
	char			name[MAX_QPATH], base[MAX_QPATH];
	fileHandle_t	f;
	int				len, i, bad = 0;
	char			*p, *line;

	Crowd_RegisterCvars();
	memset( &crowd, 0, sizeof( crowd ) );
	for ( i = 0; i < CROWD_MAX_LIVE; i++ ) {
		crowd.live[i].spot = -1;
	}
	for ( i = 0; i < CROWD_MAX_BIRDS; i++ ) {
		crowd.birds[i].flock = -1;
	}
	COM_StripExtension( cgs.mapname, base, sizeof( base ) );		// maps/<map>
	Com_sprintf( name, sizeof( name ), "%s.crowd", base );
	len = trap->FS_Open( name, &f, FS_READ );
	if ( !f || len <= 0 ) {
		if ( f ) {
			trap->FS_Close( f );
		}
		return;
	}
	if ( len > CROWD_FILE_MAX ) {
		trap->Print( S_COLOR_YELLOW "WARNING: %s is %d bytes, over %d: left out\n", name, len, CROWD_FILE_MAX );
		trap->FS_Close( f );
		return;
	}
	trap->FS_Read( crowdText, len, f );
	trap->FS_Close( f );
	crowdText[len] = 0;

	for ( p = crowdText; p && *p; ) {
		char	kind[16], look[32], model[MAX_QPATH], skin[MAX_QPATH];
		char	*next = strchr( p, '\n' );

		if ( next ) {
			*next++ = 0;
		}
		line = p;
		p = next;
		while ( *line == ' ' || *line == '\t' ) {
			line++;
		}
		if ( !*line || *line == '#' || *line == '\r' ) {
			continue;
		}
		if ( sscanf( line, "%15s", kind ) != 1 ) {
			continue;
		}
		if ( !Q_stricmp( kind, "look" ) ) {
			crowdLook_t *L;
			float scale = 1.0f, yawOfs = 0.0f, lift = 0.0f;
			char root[32];

			Q_strncpyz( root, "model_root", sizeof( root ) );
			if ( crowd.numLooks >= CROWD_MAX_LOOKS
				|| sscanf( line, "%*s %31s %63s %63s %f %31s %f %f", look, model, skin, &scale, root, &yawOfs, &lift ) < 3 ) {
				bad++;
				continue;
			}
			L = &crowd.looks[crowd.numLooks++];
			Q_strncpyz( L->name, look, sizeof( L->name ) );
			Q_strncpyz( L->model, model, sizeof( L->model ) );
			L->skin = ( skin[0] && strcmp( skin, "-" ) ) ? trap->R_RegisterSkin( skin ) : 0;
			L->scale = scale > 0.0f ? scale : 1.0f;
			Q_strncpyz( L->root, root, sizeof( L->root ) );
			L->yawOfs = yawOfs;
			L->lift = lift;
		} else if ( !Q_stricmp( kind, "clips" ) ) {
			int		l, n;
			char	*s;

			if ( sscanf( line, "%*s %31s%n", look, &n ) != 1 || ( l = Crowd_FindLook( look ) ) < 0 ) {
				bad++;
				continue;
			}
			for ( s = line + n; crowd.looks[l].numClips < CROWD_MAX_CLIPS; ) {
				char	*end;
				long	a = strtol( s, &end, 10 ), b;

				if ( end == s ) {
					break;
				}
				s = end;
				b = strtol( s, &end, 10 );
				if ( end == s ) {
					break;
				}
				s = end;
				crowd.looks[l].clipFirst[crowd.looks[l].numClips] = (int)a;
				crowd.looks[l].clipLast[crowd.looks[l].numClips] = (int)b;
				crowd.looks[l].numClips++;
			}
		} else if ( !Q_stricmp( kind, "prop" ) ) {
			crowdProp_t	*P;
			char		pname[32], bone[32];
			float		v[12];

			if ( crowd.numProps >= CROWD_MAX_PROPS
				|| sscanf( line, "%*s %31s %63s %31s %f %f %f %f %f %f %f %f %f %f %f %f", pname, model, bone, &v[0], &v[1],
					&v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9], &v[10], &v[11] ) != 15 ) {
				bad++;
				continue;
			}
			P = &crowd.props[crowd.numProps++];
			Q_strncpyz( P->name, pname, sizeof( P->name ) );
			Q_strncpyz( P->bone, bone, sizeof( P->bone ) );
			P->model = trap->R_RegisterModel( model );
			VectorSet( P->ofs, v[0], v[1], v[2] );
			VectorSet( P->axis[0], v[3], v[4], v[5] );
			VectorSet( P->axis[1], v[6], v[7], v[8] );
			VectorSet( P->axis[2], v[9], v[10], v[11] );
		} else if ( !Q_stricmp( kind, "job" ) ) {
			crowdJob_t	*J;
			char		jname[48];
			int			l, n;

			if ( crowd.numJobs >= CROWD_MAX_JOBS || sscanf( line, "%*s %31s %47s%n", look, jname, &n ) != 2
				|| ( l = Crowd_FindLook( look ) ) < 0 ) {
				bad++;
				continue;
			}
			J = &crowd.jobs[crowd.numJobs];
			memset( J, 0, sizeof( *J ) );
			Q_strncpyz( J->name, jname, sizeof( J->name ) );
			J->look = (short)l;
			if ( !Crowd_ParseJob( J, line + n ) ) {
				bad++;
				continue;
			}
			crowd.numJobs++;
		} else if ( !Q_stricmp( kind, "spot" ) ) {
			crowdSpot_t	*s;
			int			l;
			float		x, y, z, yaw, on, off;
			char		jname[48];

			jname[0] = 0;
			if ( crowd.numSpots >= CROWD_MAX_SPOTS
				|| sscanf( line, "%*s %31s %f %f %f %f %f %f %47s", look, &x, &y, &z, &yaw, &on, &off, jname ) < 7
				|| ( l = Crowd_FindLook( look ) ) < 0 ) {
				bad++;
				continue;
			}
			s = &crowd.spots[crowd.numSpots++];
			s->job = (short)( jname[0] ? Crowd_FindJob( l, jname ) : -1 );
			VectorSet( s->org, x, y, z );
			s->yaw = yaw;
			s->hourOn = on;
			s->hourOff = off;
			s->look = (short)l;
		} else if ( !Q_stricmp( kind, "flock" ) ) {
			crowdFlock_t	*F;
			int				l, n;
			float			a[6], speed;

			if ( crowd.numFlocks >= CROWD_MAX_FLOCKS
				|| sscanf( line, "%*s %31s %f %f %f %f %f %f %d %f", look, &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &n,
					&speed ) != 9
				|| ( l = Crowd_FindLook( look ) ) < 0 || n < 1 ) {
				bad++;
				continue;
			}
			F = &crowd.flocks[crowd.numFlocks++];
			VectorSet( F->mins, a[0], a[1], a[2] );
			VectorSet( F->maxs, a[3], a[4], a[5] );
			F->look = (short)l;
			F->numBirds = (short)n;
			F->speed = speed > 1.0f ? speed : 400.0f;
		} else {
			bad++;
		}
	}
	crowd.loaded = crowd.numLooks > 0 && ( crowd.numSpots > 0 || crowd.numFlocks > 0 );
	trap->Print( "%s: %d looks, %d jobs, %d props, %d spots, %d flocks%s\n", name, crowd.numLooks, crowd.numJobs, crowd.numProps,
		crowd.numSpots, crowd.numFlocks,
		bad ? va( ", %d lines not understood", bad ) : "" );
}

// a pooled instance of the look, or a new one (NULL past CROWD_MAX_INST or when the model fails)
static int Crowd_TakeInstance( int look ) {
	crowdLook_t	*L = &crowd.looks[look];
	crowdInst_t	*I;
	int			i;

	for ( i = 0; i < crowd.numInst; i++ ) {
		if ( !crowd.inst[i].inUse && crowd.inst[i].look == look && crowd.inst[i].ghoul2 ) {
			crowd.inst[i].inUse = qtrue;
			return i;
		}
	}
	if ( crowd.numInst >= CROWD_MAX_INST ) {
		return -1;
	}
	I = &crowd.inst[crowd.numInst];
	memset( I, 0, sizeof( *I ) );
	trap->G2API_InitGhoul2Model( &I->ghoul2, L->model, 0, L->skin, 0, 0, 0 );
	if ( !I->ghoul2 || !trap->G2_HaveWeGhoul2Models( I->ghoul2 ) ) {
		// a model that is not there still gives an instance, with no model in it
		if ( I->ghoul2 ) {
			trap->G2API_CleanGhoul2Models( &I->ghoul2 );
		}
		I->ghoul2 = NULL;
		trap->Print( S_COLOR_YELLOW "WARNING: crowd look '%s' failed to load '%s'\n", L->name, L->model );
		L->numClips = -1;		// (not tried again)
		return -1;
	}
	if ( L->skin ) {
		trap->G2API_SetSkin( I->ghoul2, 0, L->skin, L->skin );
	}
	I->look = (short)look;
	I->inUse = qtrue;
	crowd.made++;
	return crowd.numInst++;
}

// frames first..last from <into> ms in, blended from the pose before over blendMs
static void Crowd_Play( crowdLive_t *c, int first, int last, int blendMs, int into ) {
	const crowdLook_t	*L = &crowd.looks[crowd.spots[c->spot].look];
	int					len = (int)( ( last - first ) * 50.0f / c->speed );	// the animation library runs at 20 frames a second

	len = len > 0 ? len : 1;
	into = into > 0 ? into % len : 0;
	trap->G2API_SetBoneAnim( crowd.inst[c->inst].ghoul2, 0, L->root, first, last,
		BONE_ANIM_OVERRIDE_FREEZE | ( blendMs > 0 ? BONE_ANIM_BLEND : 0 ), c->speed, cg.time - into, -1, blendMs );
	c->clipStart = cg.time - into;
	c->clipEnd = c->clipStart + len;
}

// the actor's move over a clip that ended, turned by where it faces now
static void Crowd_Move( crowdLive_t *c, const float *mv ) {
	const crowdSpot_t	*s = &crowd.spots[c->spot];
	const float			a = DEG2RAD( s->yaw + crowd.looks[s->look].yawOfs + c->turned );

	c->moved[0] += cos( a ) * mv[0] - sin( a ) * mv[1];
	c->moved[1] += sin( a ) * mv[0] + cos( a ) * mv[1];
	c->turned += mv[2];
}

static qboolean Crowd_Moves( const float *mv ) {
	return ( fabs( mv[0] ) + fabs( mv[1] ) > 0.5f || fabs( mv[2] ) > 1.0f ) ? qtrue : qfalse;
}

// a loop; blended over W3's 0.2 s unless the clip before moved the actor (the move is made at once, so a blend would
// slide the old pose by it)
static void Crowd_JobLoop( crowdLive_t *c, const crowdJob_t *J, int blendMs, int into ) {
	c->phase = CROWD_PHASE_LOOP;
	Crowd_Play( c, J->loopFirst[c->clip], J->loopLast[c->clip], blendMs, into );
}

// a job's next clip once the one playing ends, or its stop when it goes off duty
// a job's next clip once the one playing ends: the loops in W3's order, the stop after the loop when off duty
static void Crowd_JobStep( crowdLive_t *c, const crowdJob_t *J, qboolean onDuty ) {
	const qboolean	lineup = cg_crowdDebug.integer == 3;
	const float		*mv;

	if ( c->phase == CROWD_PHASE_DONE || cg.time < c->clipEnd ) {
		return;		// (after the stop the last frame holds until the character goes)
	}
	switch ( c->phase ) {
	case CROWD_PHASE_START:
		Crowd_Move( c, J->startMove );
		c->clip = c->rep = 0;
		Crowd_JobLoop( c, J, Crowd_Moves( J->startMove ) ? 0 : 200, 0 );
		break;
	case CROWD_PHASE_LOOP:
		mv = J->loopMove[c->clip];
		Crowd_Move( c, mv );
		if ( ( lineup || onDuty ) && ++c->rep < ( lineup ? Q_min( 2, J->loopTimes[c->clip] ) : J->loopTimes[c->clip] ) ) {
			Crowd_JobLoop( c, J, Crowd_Moves( mv ) ? 0 : 200, 0 );		// the same loop again (its node's iterations)
			break;
		}
		c->rep = 0;
		if ( ( lineup ? c->clip == J->numLoops - 1 : !onDuty ) && J->stopLast ) {
			c->phase = CROWD_PHASE_STOP;
			Crowd_Play( c, J->stopFirst, J->stopLast, Crowd_Moves( mv ) ? 0 : 200, 0 );
			break;
		}
		if ( !lineup && !onDuty ) {
			c->phase = CROWD_PHASE_DONE;	// no stop: holds the loop's last frame
			break;
		}
		c->clip = ( c->clip + 1 ) % J->numLoops;
		Crowd_JobLoop( c, J, Crowd_Moves( mv ) ? 0 : 200, 0 );
		break;
	case CROWD_PHASE_STOP:
		if ( !lineup ) {
			c->phase = CROWD_PHASE_DONE;
			break;
		}
		// the lineup again from the spot
		c->moved[0] = c->moved[1] = c->turned = 0.0f;
		c->clip = c->rep = 0;
		if ( J->startLast ) {
			c->phase = CROWD_PHASE_START;
			Crowd_Play( c, J->startFirst, J->startLast, 0, 0 );
		} else {
			Crowd_JobLoop( c, J, 0, 0 );
		}
		break;
	}
}

// whether a job's props are in hand now: through the loops, from half way into the start, until half way into the stop
static qboolean Crowd_PropsInHand( const crowdLive_t *c ) {
	const int half = c->clipStart + ( c->clipEnd - c->clipStart ) / 2;

	switch ( c->phase ) {
	case CROWD_PHASE_LOOP:
		return qtrue;
	case CROWD_PHASE_START:
		return cg.time >= half ? qtrue : qfalse;
	case CROWD_PHASE_STOP:
		return cg.time < half ? qtrue : qfalse;
	default:
		return qfalse;
	}
}

static int Crowd_Bolt( crowdInst_t *I, const char *bone ) {
	int k;

	for ( k = 0; k < CROWD_INST_BOLTS; k++ ) {
		if ( I->boltBone[k] == bone ) {
			return I->bolt[k];
		}
		if ( !I->boltBone[k] ) {
			I->boltBone[k] = bone;
			I->bolt[k] = trap->G2API_AddBolt( I->ghoul2, 0, bone );
			return I->bolt[k];
		}
	}
	return -1;
}

static void Crowd_DrawProps( const crowdLive_t *c, const crowdJob_t *J, const refEntity_t *body, const vec3_t angles ) {
	crowdInst_t	*I = &crowd.inst[c->inst];
	int			k, j;

	for ( k = 0; k < J->numProps; k++ ) {
		const crowdProp_t	*P = &crowd.props[J->props[k]];
		const int			bolt = P->model ? Crowd_Bolt( I, P->bone ) : -1;
		mdxaBone_t			m;
		refEntity_t			ent;
		vec3_t				bo, bx[3], scale;

		if ( bolt < 0 ) {
			continue;
		}
		VectorCopy( body->modelScale, scale );
		if ( !trap->G2API_GetBoltMatrix( I->ghoul2, 0, bolt, &m, angles, body->origin, cg.time, cgs.gameModels, scale ) ) {
			continue;
		}
		VectorSet( bo, m.matrix[0][3], m.matrix[1][3], m.matrix[2][3] );
		for ( j = 0; j < 3; j++ ) {
			VectorSet( bx[j], m.matrix[0][j], m.matrix[1][j], m.matrix[2][j] );
			VectorNormalize( bx[j] );
		}
		if ( cg_crowdDebug.integer == 5 && cg.time >= crowd.nextReport ) {
			trap->Print( "  bolt %d %s %s: o %.2f %.2f %.2f  x %.4f %.4f %.4f  y %.4f %.4f %.4f  z %.4f %.4f %.4f  |x| %.3f\n",
				c->inst, crowd.looks[crowd.spots[c->spot].look].name, P->bone, bo[0], bo[1], bo[2], bx[0][0], bx[0][1],
				bx[0][2], bx[1][0], bx[1][1], bx[1][2], bx[2][0], bx[2][1], bx[2][2],
				sqrtf( m.matrix[0][0] * m.matrix[0][0] + m.matrix[1][0] * m.matrix[1][0] + m.matrix[2][0] * m.matrix[2][0] ) );
		}
		memset( &ent, 0, sizeof( ent ) );
		ent.reType = RT_MODEL;
		ent.hModel = P->model;
		ent.renderfx = RF_NOSHADOW | RF_LIGHTING_ORIGIN;		// lit as the hand holding it
		ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
		for ( j = 0; j < 3; j++ ) {
			bo[j] += P->ofs[0] * bx[0][j] + P->ofs[1] * bx[1][j] + P->ofs[2] * bx[2][j];
		}
		for ( j = 0; j < 3; j++ ) {
			VectorScale( bx[0], P->axis[j][0], ent.axis[j] );
			VectorMA( ent.axis[j], P->axis[j][1], bx[1], ent.axis[j] );
			VectorMA( ent.axis[j], P->axis[j][2], bx[2], ent.axis[j] );
		}
		VectorCopy( bo, ent.origin );
		VectorCopy( bo, ent.oldorigin );
		VectorCopy( body->lightingOrigin, ent.lightingOrigin );
		trap->R_AddRefEntityToScene( &ent );
	}
}

// a spot's height on this map's floor, once, when it first gets a character: W3's action points stand on W3's own
// floors, and a stage, a step or a deck of the converted map may sit higher or lower (musicians floated over the
// square, people stood in a pier's planks). A spot in a wall keeps W3's height. A spot over open air is ruled out:
// W3 stood it on something this map does not have (scaffolding, a balcony, a roof of another layer), and a person
// there hangs in the air.
static void Crowd_Ground( crowdSpot_t *s ) {
	static const vec3_t	mins = { -6.0f, -6.0f, 0.0f }, maxs = { 6.0f, 6.0f, 1.0f };
	trace_t				tr;
	vec3_t				start, end;

	if ( s->grounded ) {
		return;
	}
	s->grounded = qtrue;
	VectorCopy( s->org, start );
	VectorCopy( s->org, end );
	start[2] += CROWD_GROUND_UP;
	end[2] -= CROWD_GROUND_DOWN;
	CG_Trace( &tr, start, mins, maxs, end, ENTITYNUM_NONE, CONTENTS_SOLID | CONTENTS_TERRAIN );
	if ( !tr.startsolid && !tr.allsolid && tr.fraction < 1.0f && tr.plane.normal[2] > 0.7f ) {
		s->org[2] = tr.endpos[2];
	} else if ( !tr.startsolid && !tr.allsolid && tr.fraction >= 1.0f ) {
		s->air = qtrue;
		if ( cg_crowdDebug.integer ) {
			trap->Print( "crowd: spot %d at %.0f %.0f %.0f has no floor within %.0f u, left empty\n", (int)( s - crowd.spots ),
				s->org[0], s->org[1], s->org[2], CROWD_GROUND_DOWN );
		}
	}
}

// a character on the spot, playing its look's loops from a random one and a random point in it (people in step look
// like a machine)
static void Crowd_Spawn( int spot ) {
	crowdSpot_t	*s = &crowd.spots[spot];
	crowdLook_t	*L = &crowd.looks[s->look];
	crowdLive_t	*c = NULL;
	int			i, inst, len;

	if ( L->numClips < 0 ) {
		return;
	}
	for ( i = 0; i < CROWD_MAX_LIVE; i++ ) {
		if ( crowd.live[i].spot < 0 ) {
			c = &crowd.live[i];
			break;
		}
	}
	if ( !c || ( inst = Crowd_TakeInstance( s->look ) ) < 0 ) {
		return;
	}
	Crowd_Ground( s );
	c->spot = spot;
	c->far = qfalse;
	c->inst = inst;
	c->speed = 0.92f + 0.16f * flrand( 0.0f, 1.0f );
	s->live = (short)( c - crowd.live + 1 );
	if ( s->job >= 0 ) {
		const crowdJob_t *J = &crowd.jobs[s->job];

		c->moved[0] = c->moved[1] = c->turned = 0.0f;
		if ( cg_crowdDebug.integer == 3 ) {
			c->clip = c->rep = 0;
			if ( J->startLast ) {
				c->phase = CROWD_PHASE_START;
				Crowd_Play( c, J->startFirst, J->startLast, 0, 0 );
			} else {
				Crowd_JobLoop( c, J, 0, 0 );
			}
		} else {
			// already at work, part way into a loop: the start's move made (the loops' moves before it are left out),
			// the loop drawn by its share of the job's time (a node that iterates 30 times is where they mostly are)
			int		k, total = 0, pick;

			if ( J->startLast ) {
				Crowd_Move( c, J->startMove );
			}
			for ( k = 0; k < J->numLoops; k++ ) {
				total += ( J->loopLast[k] - J->loopFirst[k] ) * J->loopTimes[k];
			}
			pick = total > 0 ? (int)( flrand( 0.0f, 1.0f ) * total ) : 0;
			for ( k = 0; k < J->numLoops - 1; k++ ) {
				const int run = ( J->loopLast[k] - J->loopFirst[k] ) * J->loopTimes[k];

				if ( pick < run ) {
					break;
				}
				pick -= run;
			}
			c->clip = k;
			c->rep = J->loopTimes[k] > 1 ? rand() % J->loopTimes[k] : 0;
			Crowd_JobLoop( c, J, 0, rand() );
		}
	} else if ( L->numClips > 0 ) {
		c->clip = rand() % L->numClips;
		len = (int)( ( L->clipLast[c->clip] - L->clipFirst[c->clip] ) * 50.0f / c->speed );
		len = len > 0 ? len : 1;
		{
			const int into = rand() % len;

			trap->G2API_SetBoneAnim( crowd.inst[inst].ghoul2, 0, L->root, L->clipFirst[c->clip], L->clipLast[c->clip],
				BONE_ANIM_OVERRIDE_FREEZE, c->speed, cg.time - into, -1, 0 );
			c->clipEnd = cg.time - into + len;
		}
	} else {
		trap->G2API_SetBoneAnim( crowd.inst[inst].ghoul2, 0, L->root, 0, 1, BONE_ANIM_OVERRIDE_LOOP, 1.0f, cg.time, -1, 0 );
		c->clipEnd = 0;
	}
	crowd.numLive++;
	crowd.spawned++;
}

static void Crowd_Despawn( crowdLive_t *c ) {
	crowd.spots[c->spot].live = 0;
	crowd.inst[c->inst].inUse = qfalse;		// back to the look's pool
	c->spot = -1;
	crowd.numLive--;
	crowd.despawned++;
}

static qboolean Crowd_Seen( const vec3_t org, float radius ) {
	return CG_CullPointAndRadius( org, radius ) ? qfalse : qtrue;
}

static qboolean Crowd_SpotSeen( const crowdSpot_t *s ) {
	vec3_t mid;

	VectorCopy( s->org, mid );
	mid[2] += 36.0f;
	return Crowd_Seen( mid, 72.0f );
}

// whether someone already stands at the spot: W3 places several action points on one place (one per layer, day
// and night jobs), each with its own worker, and a job's root motion can walk a character onto a neighbour's spot
static qboolean Crowd_SpotTaken( const crowdSpot_t *s ) {
	int i;

	for ( i = 0; i < CROWD_MAX_LIVE; i++ ) {
		const crowdLive_t	*c = &crowd.live[i];
		const crowdSpot_t	*o;
		float				dx, dy;

		if ( c->spot < 0 ) {
			continue;
		}
		o = &crowd.spots[c->spot];
		dx = o->org[0] + ( o->job >= 0 ? c->moved[0] : 0.0f ) - s->org[0];
		dy = o->org[1] + ( o->job >= 0 ? c->moved[1] : 0.0f ) - s->org[1];
		if ( dx * dx + dy * dy < CROWD_ROOM * CROWD_ROOM && fabs( o->org[2] - s->org[2] ) < 48.0f ) {
			return qtrue;
		}
	}
	return qfalse;
}

typedef struct {
	int		spot;
	float	dist2;
} crowdCand_t;

static crowdCand_t crowdCand[CROWD_MAX_SPOTS];

static int Crowd_CandCmp( const void *a, const void *b ) {
	const float d = ( (const crowdCand_t *)a )->dist2 - ( (const crowdCand_t *)b )->dist2;
	return d < 0.0f ? -1 : d > 0.0f ? 1 : 0;
}

// choose who stands where: give back the far and the off-duty (once out of view), fill the nearest free spots
static void Crowd_Choose( void ) {
	const float	hour = CG_SceneHour();
	const int	cap = Com_Clampi( 0, CROWD_MAX_LIVE, cg_crowdMax.integer );
	const float	spawnD = cg_crowdSpawnDist.value, despawnD = Q_max( cg_crowdDespawnDist.value, spawnD );
	const float	spawn2 = spawnD * spawnD, despawn2 = despawnD * despawnD;
	qboolean	anywhere;
	int			i, n = 0, worstAt;
	vec3_t		eye;
	static int	swept;

	if ( cg_crowdDebug.integer == 7 && swept != crowd.numSpots ) {
		int air = 0;

		swept = crowd.numSpots;
		for ( i = 0; i < crowd.numSpots; i++ ) {
			Crowd_Ground( &crowd.spots[i] );
			air += crowd.spots[i].air;
		}
		trap->Print( "crowd: %d of %d spots over open air\n", air, crowd.numSpots );
	}
	VectorCopy( cg.refdef.vieworg, eye );
	// the first fill and after a jump (a teleport, a respawn) may put people in view: there is no "before" to pop from
	anywhere = !cg_crowdHidden.integer || !crowd.haveEye || DistanceSquared( eye, crowd.lastEye ) > spawn2 * 0.25f;
	VectorCopy( eye, crowd.lastEye );
	crowd.haveEye = qtrue;

	for ( i = 0; i < CROWD_MAX_LIVE; i++ ) {
		crowdLive_t	*c = &crowd.live[i];
		crowdSpot_t	*s;

		if ( c->spot < 0 ) {
			continue;
		}
		s = &crowd.spots[c->spot];
		if ( DistanceSquared( s->org, eye ) > despawn2 ) {
			Crowd_Despawn( c );
		} else if ( !Crowd_OnDuty( s, hour ) && ( anywhere || !Crowd_SpotSeen( s ) ) ) {
			Crowd_Despawn( c );		// home time, once nobody sees them go
		}
	}
	for ( i = 0; i < crowd.numSpots; i++ ) {
		const crowdSpot_t *s = &crowd.spots[i];
		float d2;

		if ( s->live || s->air || !Crowd_OnDuty( s, hour ) ) {
			continue;
		}
		d2 = DistanceSquared( s->org, eye );
		if ( d2 < spawn2 ) {
			crowdCand[n].spot = i;
			crowdCand[n].dist2 = d2;
			n++;
		}
	}
	qsort( crowdCand, n, sizeof( crowdCand[0] ), Crowd_CandCmp );
	for ( i = 0; i < n; i++ ) {
		crowdSpot_t *s = &crowd.spots[crowdCand[i].spot];

		Crowd_Ground( s );		// before it is judged: a spot over open air takes nobody's place
		if ( s->air ) {
			continue;
		}
		if ( Crowd_SpotTaken( s ) ) {
			continue;		// someone stands there already
		}
		if ( crowd.numLive >= cap ) {
			// full: a nearer free spot takes the place of the farthest character out of view
			float	worst = crowdCand[i].dist2;
			int		k;

			worstAt = -1;
			for ( k = 0; k < CROWD_MAX_LIVE; k++ ) {
				const crowdLive_t *c = &crowd.live[k];
				float d2;

				if ( c->spot < 0 ) {
					continue;
				}
				d2 = DistanceSquared( crowd.spots[c->spot].org, eye );
				if ( d2 > worst && ( anywhere || !Crowd_SpotSeen( &crowd.spots[c->spot] ) ) ) {
					worst = d2;
					worstAt = k;
				}
			}
			if ( worstAt < 0 ) {
				break;		// everyone live is nearer, or in view
			}
			if ( !anywhere && Crowd_SpotSeen( s ) ) {
				continue;
			}
			Crowd_Despawn( &crowd.live[worstAt] );
		} else if ( !anywhere && Crowd_SpotSeen( s ) ) {
			continue;		// made out of view only
		}
		Crowd_Spawn( crowdCand[i].spot );
	}
}

static float Crowd_Rand( float lo, float hi ) {
	return lo + ( hi - lo ) * flrand( 0.0f, 1.0f );
}

static void Crowd_RandomIn( const crowdFlock_t *F, vec3_t out ) {
	int k;

	for ( k = 0; k < 3; k++ ) {
		out[k] = Crowd_Rand( F->mins[k], F->maxs[k] );
	}
}

static void Crowd_BirdAnim( crowdBird_t *b, const crowdLook_t *L, qboolean flap ) {
	const int c = ( flap || L->numClips < 2 ) ? 0 : 1;

	b->flapping = flap;
	if ( L->numClips > 0 ) {
		trap->G2API_SetBoneAnim( crowd.inst[b->inst].ghoul2, 0, L->root, L->clipFirst[c], L->clipLast[c],
			BONE_ANIM_OVERRIDE_LOOP | BONE_ANIM_BLEND, flap ? b->speed : 1.0f, cg.time - rand() % 400, -1, 200 );
	}
}

// a flock comes alive when the eye is near its box: its birds split into groups that fly at the flock's speed toward
// a point in the box and pick another on reaching it (W3's lairs: groups merge and split, no circling without a
// target); each bird keeps its own place in its group
static void Crowd_FlockStart( int f ) {
	crowdFlock_t		*F = &crowd.flocks[f];
	const crowdLook_t	*L = &crowd.looks[F->look];
	int					g, i, made = 0;

	if ( L->numClips < 0 ) {
		return;
	}
	F->active = qtrue;
	F->numGroups = Com_Clampi( 1, CROWD_FLOCK_GROUPS, ( F->numBirds + 15 ) / 16 );
	for ( g = 0; g < F->numGroups; g++ ) {
		Crowd_RandomIn( F, F->groupPos[g] );
		Crowd_RandomIn( F, F->groupGoal[g] );
		VectorSubtract( F->groupGoal[g], F->groupPos[g], F->groupDir[g] );
		VectorNormalize( F->groupDir[g] );
	}
	for ( i = 0; i < CROWD_MAX_BIRDS && made < F->numBirds; i++ ) {
		crowdBird_t	*b = &crowd.birds[i];
		float		spread;

		if ( b->flock >= 0 ) {
			continue;
		}
		if ( ( b->inst = Crowd_TakeInstance( F->look ) ) < 0 ) {
			break;
		}
		b->flock = f;
		b->group = made % F->numGroups;
		spread = 75.0f * sqrtf( (float)( F->numBirds / F->numGroups + 1 ) );		// ~2 m apart (W3's spacing)
		VectorSet( b->offset, Crowd_Rand( -spread, spread ), Crowd_Rand( -spread, spread ), Crowd_Rand( -spread, spread ) * 0.4f );
		VectorAdd( F->groupPos[b->group], b->offset, b->pos );
		VectorScale( F->groupDir[b->group], F->speed, b->vel );
		b->yaw = vectoyaw( b->vel );
		b->roll = 0.0f;
		b->scale = Crowd_Rand( 0.9f, 1.1f );
		b->speed = Crowd_Rand( 0.85f, 1.15f );
		b->stateEnd = cg.time + rand() % 2000;
		Crowd_BirdAnim( b, L, ( rand() & 1 ) ? qtrue : qfalse );
		made++;
		crowd.numBirds++;
	}
}

static void Crowd_FlockStop( int f ) {
	int i;

	for ( i = 0; i < CROWD_MAX_BIRDS; i++ ) {
		if ( crowd.birds[i].flock == f ) {
			crowd.inst[crowd.birds[i].inst].inUse = qfalse;
			crowd.birds[i].flock = -1;
			crowd.numBirds--;
		}
	}
	crowd.flocks[f].active = qfalse;
}

static void Crowd_Flocks( void ) {
	const float	reach = cg_crowdFlockDist.value;
	float		dt = ( cg.time - crowd.lastBirdTime ) * 0.001f;
	int			f, g, i, chased = -1;
	refEntity_t	ent;

	crowd.lastBirdTime = cg.time;
	if ( dt <= 0.0f || dt > 0.25f ) {
		dt = dt > 0.0f ? 0.25f : 0.0f;
	}
	for ( f = 0; f < crowd.numFlocks; f++ ) {
		crowdFlock_t	*F = &crowd.flocks[f];
		const float		*eye = cg.refdef.vieworg;
		qboolean		near = cg_crowdFlocks.integer ? qtrue : qfalse;
		int				k;

		for ( k = 0; k < 3 && near; k++ ) {
			if ( eye[k] < F->mins[k] - reach || eye[k] > F->maxs[k] + reach ) {
				near = qfalse;
			}
		}
		if ( near && !F->active ) {
			Crowd_FlockStart( f );
		} else if ( !near && F->active ) {
			Crowd_FlockStop( f );
		}
		if ( !F->active ) {
			continue;
		}
		for ( g = 0; g < F->numGroups; g++ ) {
			vec3_t	want;
			float	turn;

			if ( DistanceSquared( F->groupPos[g], F->groupGoal[g] ) < 400.0f * 400.0f ) {
				Crowd_RandomIn( F, F->groupGoal[g] );
			}
			VectorSubtract( F->groupGoal[g], F->groupPos[g], want );
			VectorNormalize( want );
			turn = Q_min( 1.0f, dt * 1.2f );		// a wide turn, ~1 radian a second
			for ( k = 0; k < 3; k++ ) {
				F->groupDir[g][k] += ( want[k] - F->groupDir[g][k] ) * turn;
			}
			VectorNormalize( F->groupDir[g] );
			VectorMA( F->groupPos[g], F->speed * dt, F->groupDir[g], F->groupPos[g] );
		}
	}

	for ( i = 0; i < CROWD_MAX_BIRDS; i++ ) {
		crowdBird_t			*b = &crowd.birds[i];
		crowdFlock_t		*F;
		const crowdLook_t	*L;
		vec3_t				target, want, angles, flight[3];
		float				yaw, dyaw, len, top;
		int					j;

		if ( b->flock < 0 ) {
			continue;
		}
		F = &crowd.flocks[b->flock];
		L = &crowd.looks[F->look];
		// steer toward its place in the group, no faster than 1.4 times the flock's speed
		VectorAdd( F->groupPos[b->group], b->offset, target );
		VectorSubtract( target, b->pos, want );
		VectorScale( want, 1.5f, want );
		VectorMA( want, F->speed, F->groupDir[b->group], want );
		top = F->speed * 1.4f * b->speed;
		len = VectorLength( want );
		if ( len > top ) {
			VectorScale( want, top / len, want );
		}
		for ( j = 0; j < 3; j++ ) {
			b->vel[j] += ( want[j] - b->vel[j] ) * Q_min( 1.0f, dt * 2.0f );
		}
		VectorMA( b->pos, dt, b->vel, b->pos );
		// face the flight, banked into the turn
		yaw = vectoyaw( b->vel );
		dyaw = AngleSubtract( yaw, b->yaw );
		b->yaw = yaw;
		b->roll += ( Com_Clamp( -45.0f, 45.0f, -dyaw / Q_max( dt, 0.001f ) * 0.5f ) - b->roll ) * Q_min( 1.0f, dt * 4.0f );
		// beat the wings climbing or speeding up, glide otherwise; each lasts a while
		if ( cg.time >= b->stateEnd ) {
			const qboolean flap = ( b->vel[2] > F->speed * 0.1f || VectorLength( b->vel ) < F->speed * 0.9f
				|| ( rand() % 3 ) == 0 ) ? qtrue : qfalse;

			if ( flap != b->flapping ) {
				Crowd_BirdAnim( b, L, flap );
			}
			b->stateEnd = cg.time + 800 + rand() % 1600;
		}
		if ( cg_crowdDebug.integer == 6 ) {
			// the view rides beside the first flying bird, behind its left wing, looking at it (the frustum the
			// culling uses stays the client's, so no bird is culled while it runs)
			if ( chased < 0 ) {
				vec3_t	fwd, side, cam, look, va;

				chased = i;
				VectorSet( fwd, b->vel[0], b->vel[1], 0.0f );
				if ( VectorNormalize( fwd ) < 1.0f ) {
					VectorSet( fwd, 1.0f, 0.0f, 0.0f );
				}
				VectorSet( side, -fwd[1], fwd[0], 0.0f );
				VectorMA( b->pos, -60.0f, fwd, cam );
				VectorMA( cam, 45.0f, side, cam );
				cam[2] += 12.0f;
				VectorSubtract( b->pos, cam, look );
				vectoangles( look, va );
				VectorCopy( cam, cg.refdef.vieworg );
				AnglesToAxis( va, cg.refdef.viewaxis );
				if ( cg.time >= crowd.nextReport ) {
					trap->Print( "  bird %d vel %.0f %.0f %.0f yaw %.1f roll %.1f flap %d\n", i, b->vel[0], b->vel[1],
						b->vel[2], b->yaw, b->roll, b->flapping );
				}
			}
		} else if ( !Crowd_Seen( b->pos, 32.0f ) ) {
			continue;
		}
		memset( &ent, 0, sizeof( ent ) );
		ent.reType = RT_MODEL;
		ent.ghoul2 = crowd.inst[b->inst].ghoul2;
		ent.renderfx = RF_NOSHADOW;
		ent.customSkin = L->skin;
		ent.radius = 32.0f * L->scale * b->scale;
		ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
		VectorCopy( b->pos, ent.origin );
		VectorCopy( b->pos, ent.oldorigin );
		VectorCopy( b->pos, ent.lightingOrigin );
		// the flight's own frame (forward along the velocity, pitched by the climb, banked into the turn), then the model
		// turned in it by its yaw offset: added to the yaw before pitch and bank, the offset made the bank tip the nose
		// and the climb roll the wings (the bird faces -Y: its wing line is the entity's forward)
		VectorSet( angles, -Com_Clamp( -30.0f, 30.0f, RAD2DEG( atan2f( b->vel[2], sqrtf( b->vel[0] * b->vel[0] + b->vel[1] * b->vel[1] ) + 1.0f ) ) ),
			b->yaw, b->roll );
		AnglesToAxis( angles, flight );
		{
			const float co = cos( DEG2RAD( L->yawOfs ) ), si = sin( DEG2RAD( L->yawOfs ) );

			for ( j = 0; j < 3; j++ ) {
				ent.axis[0][j] = co * flight[0][j] + si * flight[1][j];
				ent.axis[1][j] = -si * flight[0][j] + co * flight[1][j];
				ent.axis[2][j] = flight[2][j];
			}
		}
		{
			const float sc = L->scale * b->scale;

			VectorSet( ent.modelScale, sc, sc, sc );
			if ( sc != 1.0f ) {
				for ( j = 0; j < 3; j++ ) {
					VectorScale( ent.axis[j], sc, ent.axis[j] );
				}
				ent.nonNormalizedAxes = qtrue;
			}
		}
		trap->R_AddRefEntityToScene( &ent );
		crowd.drawn++;
	}
}

// every frame, from CG_DrawActive beside the misc_model_ghoul2 models
void CG_Crowd_Draw( void ) {
	refEntity_t	ent;
	int			i;
	float		hour;

	if ( !crowd.loaded ) {
		return;
	}
	if ( cg.time >= crowd.nextTick || cg.time < crowd.nextTick - 1000 ) {
		Crowd_UpdateCvars();
	}
	if ( !cg_crowd.integer ) {
		if ( crowd.numLive ) {
			for ( i = 0; i < CROWD_MAX_LIVE; i++ ) {
				if ( crowd.live[i].spot >= 0 ) {
					Crowd_Despawn( &crowd.live[i] );
				}
			}
		}
		for ( i = 0; i < crowd.numFlocks; i++ ) {
			if ( crowd.flocks[i].active ) {
				Crowd_FlockStop( i );
			}
		}
		return;
	}
	if ( cg.time >= crowd.nextTick || cg.time < crowd.nextTick - 1000 ) {
		Crowd_Choose();
		crowd.nextTick = cg.time + CROWD_TICK_MS;
	}
	crowd.drawn = 0;
	hour = CG_SceneHour();
	Crowd_Flocks();
	for ( i = 0; i < CROWD_MAX_LIVE; i++ ) {
		crowdLive_t			*c = &crowd.live[i];
		const crowdSpot_t	*s;
		const crowdLook_t	*L;
		void				*g2;
		vec3_t				angles;
		int					j;

		if ( c->spot < 0 ) {
			continue;
		}
		s = &crowd.spots[c->spot];
		L = &crowd.looks[s->look];
		g2 = crowd.inst[c->inst].ghoul2;
		if ( s->job >= 0 ) {
			Crowd_JobStep( c, &crowd.jobs[s->job], Crowd_OnDuty( s, hour ) );
		} else if ( L->numClips > 1 && cg.time >= c->clipEnd ) {
			// the next loop, blended in over 0.6 s; the animation library runs at 20 frames a second
			c->clip = ( c->clip + 1 ) % L->numClips;
			trap->G2API_SetBoneAnim( g2, 0, L->root, L->clipFirst[c->clip], L->clipLast[c->clip],
				BONE_ANIM_OVERRIDE_FREEZE | BONE_ANIM_BLEND, c->speed, cg.time, -1, 600 );
			c->clipEnd = cg.time + (int)( ( L->clipLast[c->clip] - L->clipFirst[c->clip] ) * 50.0f / c->speed );
		} else if ( L->numClips == 1 && cg.time >= c->clipEnd ) {
			trap->G2API_SetBoneAnim( g2, 0, L->root, L->clipFirst[0], L->clipLast[0],
				BONE_ANIM_OVERRIDE_FREEZE | BONE_ANIM_BLEND, c->speed, cg.time, -1, 300 );
			c->clipEnd = cg.time + (int)( ( L->clipLast[0] - L->clipFirst[0] ) * 50.0f / c->speed );
		}
		if ( !Crowd_SpotSeen( s ) ) {
			continue;		// bones are worked out only for what is drawn
		}
		memset( &ent, 0, sizeof( ent ) );
		ent.reType = RT_MODEL;
		ent.ghoul2 = g2;
		ent.renderfx = RF_NOSHADOW;
		ent.customSkin = L->skin;
		ent.radius = 72.0f * L->scale;
		ent.shaderRGBA[0] = ent.shaderRGBA[1] = ent.shaderRGBA[2] = ent.shaderRGBA[3] = 255;
		VectorCopy( s->org, ent.origin );
		if ( s->job >= 0 ) {
			ent.origin[0] += c->moved[0];
			ent.origin[1] += c->moved[1];
		} else {
			ent.origin[2] += L->lift;
		}
		VectorCopy( ent.origin, ent.oldorigin );
		// the light sample cg_crowdLightUp over the feet (24: where a player's is, cg_players.c's lerpOrigin); props
		// take the body's, so a held prop is lit as its hand
		VectorCopy( ent.origin, ent.lightingOrigin );
		ent.lightingOrigin[2] = s->org[2] + cg_crowdLightUp.value * L->scale;
		ent.renderfx |= RF_LIGHTING_ORIGIN;
		if ( cg_crowdLodDist.value > 0.0f ) {
			// past the distance the lowest LOD; back to the renderer's rule only 10% nearer, so no flicker at the line
			c->far = Distance( ent.origin, cg.refdef.vieworg ) > cg_crowdLodDist.value * ( c->far ? 0.9f : 1.0f )
				? qtrue : qfalse;
			if ( c->far ) {
				ent.renderfx |= RF_G2MINLOD;
			}
		}
		VectorSet( angles, 0.0f, s->yaw + L->yawOfs + ( s->job >= 0 ? c->turned : 0.0f ), 0.0f );
		AnglesToAxis( angles, ent.axis );
		VectorSet( ent.modelScale, L->scale, L->scale, L->scale );
		if ( L->scale != 1.0f ) {
			for ( j = 0; j < 3; j++ ) {
				VectorScale( ent.axis[j], L->scale, ent.axis[j] );
			}
			ent.nonNormalizedAxes = qtrue;
		}
		trap->R_AddRefEntityToScene( &ent );
		if ( s->job >= 0 && crowd.jobs[s->job].numProps && Crowd_PropsInHand( c ) ) {
			Crowd_DrawProps( c, &crowd.jobs[s->job], &ent, angles );
		}
		crowd.drawn++;
		if ( cg_crowdDebug.integer == 4 && cg.time >= crowd.nextReport
			&& Distance( ent.origin, cg.refdef.vieworg ) < 800.0f ) {
			float	cur = -1.0f, sp = 0.0f;
			int		sf = 0, ef = 0, fl = 0;

			trap->G2API_GetBoneAnim( g2, L->root, cg.time, &cur, &sf, &ef, &fl, &sp, cgs.gameModels, 0 );
			trap->Print( "  crowd %d spot %d %s %s phase %d clip %d frame %.1f in %d-%d at %.0f %.0f %.0f%s\n", i, c->spot,
				L->name, s->job >= 0 ? crowd.jobs[s->job].name : "-", s->job >= 0 ? c->phase : -1, c->clip, cur, sf, ef,
				ent.origin[0], ent.origin[1], ent.origin[2], c->far ? " far" : "" );
		}
	}
	if ( cg_crowdDebug.integer && cg.time >= crowd.nextReport ) {
		trap->Print( "crowd: live %d, birds %d (drawn %d), spawned %d, despawned %d, instances %d (+%d), spots %d\n",
			crowd.numLive, crowd.numBirds, crowd.drawn, crowd.spawned, crowd.despawned, crowd.numInst, crowd.made,
			crowd.numSpots );
		if ( cg_crowdDebug.integer > 1 ) {
			int count[CROWD_MAX_LOOKS], k;

			memset( count, 0, sizeof( count ) );
			for ( k = 0; k < CROWD_MAX_LIVE; k++ ) {
				if ( crowd.live[k].spot >= 0 ) {
					count[crowd.spots[crowd.live[k].spot].look]++;
				}
			}
			for ( k = 0; k < crowd.numLooks; k++ ) {
				trap->Print( "  %s: %d live%s\n", crowd.looks[k].name, count[k], crowd.looks[k].numClips < 0 ? " (failed)" : "" );
			}
		}
		crowd.spawned = crowd.despawned = crowd.made = 0;
		crowd.nextReport = cg.time + 1000;
	}
}

// from CG_DestroyAllGhoul2 (cg_main.c)
void CG_Crowd_Shutdown( void ) {
	int i;

	for ( i = 0; i < crowd.numInst; i++ ) {
		if ( crowd.inst[i].ghoul2 && trap->G2_HaveWeGhoul2Models( crowd.inst[i].ghoul2 ) ) {
			trap->G2API_CleanGhoul2Models( &crowd.inst[i].ghoul2 );
		}
		crowd.inst[i].ghoul2 = NULL;
	}
	memset( &crowd, 0, sizeof( crowd ) );
}
