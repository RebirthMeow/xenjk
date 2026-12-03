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

// cg_movie.c -- movie mode for recording frag clips from demos (cg_movie 1).
//  - the 2D overlay is only the kill feed, chat, centre prints and the fall fade (CG_Movie_Draw2D);
//  - a beep when the viewed player kills someone (cg_movieKillSound);
//  - stock player models (and models that are not installed) drawn as models from a list
//    (cg_movieModels names a text file of "model" or "model/skin" lines), picked per player name;
//  - maps loaded under another name (cg_movieMapRemap "mp/ctf_kejim=mp/ctf_kejim_x ..."); the
//    replacement must keep the original's collision and inline models.
// Hooks: CG_ParseServerinfo (map), CG_NewClientInfo (model), CG_Obituary (feed, beep), CG_Draw2D.

#include "cg_local.h"
#include "ui/ui_shared.h"

/*
====================
Map remap
====================
*/

// Writes the replacement for mapname into out and returns qtrue when cg_movie maps it.
qboolean CG_Movie_MapRemap( const char *mapname, char *out, int outSize ) {
	const char *p;
	char pair[MAX_QPATH * 2 + 2];

	if ( !cg_movie.integer || !cg_movieMapRemap.string[0] ) {
		return qfalse;
	}
	p = cg_movieMapRemap.string;
	while ( *p ) {
		int n = 0;
		char *eq;
		while ( *p == ' ' ) {
			p++;
		}
		while ( *p && *p != ' ' && n < (int)sizeof( pair ) - 1 ) {
			pair[n++] = *p++;
		}
		pair[n] = 0;
		eq = strchr( pair, '=' );
		if ( eq ) {
			*eq = 0;
			if ( eq[1] && !Q_stricmp( pair, mapname ) ) {
				Q_strncpyz( out, eq + 1, outSize );
				trap->Print( "movie: map %s drawn as %s\n", mapname, out );
				return qtrue;
			}
		}
	}
	return qfalse;
}

/*
====================
Models
====================
*/

// JKA's own player models (assets0-3.pk3): these are replaced.
static const char *movieStockModels[] = {
	"alora", "alora2", "assassin_droid", "atst", "bespin_cop", "boba_fett", "chewbacca", "chiss", "cultist",
	"desann", "galak", "gonk", "gran", "hazardtrooper", "howler", "human_merc", "imperial", "imperial_worker",
	"interrogator", "jan", "jawa", "jedi", "jedi_hf", "jedi_hm", "jedi_kdm", "jedi_rm", "jedi_tf", "jedi_zf",
	"jeditrainer", "kyle", "lambdashuttle", "lando", "luke", "marka_ragnos", "monmothma", "morgan", "mutant_rancor",
	"noghri", "prisoner", "probe", "protocol", "r2d2", "r5d2", "rancor", "rax_joris", "rebel", "rebel_pilot",
	"reborn", "reborn_new", "reborn_twin", "reelo", "rockettrooper", "rocks", "rodian", "rosh_penin", "saber_droid",
	"saboteur", "sand_creature", "sentry", "shadowtrooper", "snowtrooper", "stormpilot", "stormtrooper",
	"swamptrooper", "swoop", "tauntaun", "tavion", "tavion_new", "tie_bomber", "tie_fighter", "trandoshan", "tusken",
	"ugnaught", "wampa", "weequay", "x-wing", "z-95",
};

#define MOVIE_MAX_POOL 128
static char moviePool[MOVIE_MAX_POOL][MAX_QPATH];
static int movieNumPool;
static int moviePoolCount = -1;	// cg_movieModels.modificationCount the pool was read for
// "name = model[/skin]" lines: that player (name without colours, any case) is always drawn as that model
#define MOVIE_MAX_FIXED 64
static char movieFixedName[MOVIE_MAX_FIXED][MAX_NETNAME];
static char movieFixedModel[MOVIE_MAX_FIXED][MAX_QPATH];
static int movieNumFixed;

static qboolean CG_Movie_ModelInstalled( const char *model ) {
	fileHandle_t f = 0;
	int len = trap->FS_Open( va( "models/players/%s/model.glm", model ), &f, FS_READ );
	if ( f ) {
		trap->FS_Close( f );
	}
	return ( f && len > 0 ) ? qtrue : qfalse;
}

static void CG_Movie_ReadPool( void ) {
	fileHandle_t f;
	int len;
	char *buf, *p;

	if ( moviePoolCount == cg_movieModels.modificationCount ) {
		return;
	}
	moviePoolCount = cg_movieModels.modificationCount;
	movieNumPool = 0;
	movieNumFixed = 0;
	if ( !cg_movieModels.string[0] ) {
		return;
	}
	len = trap->FS_Open( cg_movieModels.string, &f, FS_READ );
	if ( !f || len <= 0 ) {
		trap->Print( S_COLOR_YELLOW "movie: cg_movieModels: cannot read %s\n", cg_movieModels.string );
		if ( f ) {
			trap->FS_Close( f );
		}
		return;
	}
	buf = (char *)malloc( len + 1 );
	trap->FS_Read( buf, len, f );
	trap->FS_Close( f );
	buf[len] = 0;
	p = buf;
	while ( *p && movieNumPool < MOVIE_MAX_POOL ) {
		char line[MAX_QPATH];
		int n = 0;
		while ( *p && *p != '\n' && *p != '\r' ) {
			if ( n < MAX_QPATH - 1 ) {
				line[n++] = *p;
			}
			p++;
		}
		while ( *p == '\n' || *p == '\r' ) {
			p++;
		}
		while ( n > 0 && ( line[n - 1] == ' ' || line[n - 1] == '\t' ) ) {
			n--;
		}
		line[n] = 0;
		{
			char *s = line;
			char model[MAX_QPATH], *slash, *eq;
			while ( *s == ' ' || *s == '\t' ) {
				s++;
			}
			if ( !*s || ( *s == '#' && !isdigit( (unsigned char)s[1] ) ) || ( s[0] == '/' && s[1] == '/' ) ) {
				continue;	// ("#N = model" pins client N; any other # line is a comment)
			}
			eq = strchr( s, '=' );
			if ( eq ) {	// name = model[/skin]
				char *name = s, *m = eq + 1, *e = eq;
				while ( e > name && ( e[-1] == ' ' || e[-1] == '\t' ) ) {
					e--;
				}
				*e = 0;
				while ( *m == ' ' || *m == '\t' ) {
					m++;
				}
				Q_strncpyz( model, m, sizeof( model ) );
				slash = strchr( model, '/' );
				if ( slash ) {
					*slash = 0;
				}
				if ( !*name || !*m || movieNumFixed >= MOVIE_MAX_FIXED ) {
					continue;
				}
				if ( !CG_Movie_ModelInstalled( model ) ) {
					trap->Print( S_COLOR_YELLOW "movie: cg_movieModels: %s (for %s) is not installed\n", model, name );
					continue;
				}
				Q_strncpyz( movieFixedName[movieNumFixed], name, MAX_NETNAME );
				Q_StripColor( movieFixedName[movieNumFixed] );
				Q_strncpyz( movieFixedModel[movieNumFixed++], m, MAX_QPATH );
				continue;
			}
			Q_strncpyz( model, s, sizeof( model ) );
			slash = strchr( model, '/' );
			if ( slash ) {
				*slash = 0;
			}
			if ( !CG_Movie_ModelInstalled( model ) ) {
				trap->Print( S_COLOR_YELLOW "movie: cg_movieModels: %s is not installed\n", model );
				continue;
			}
			Q_strncpyz( moviePool[movieNumPool++], s, MAX_QPATH );
		}
	}
	free( buf );
	trap->Print( "movie: %d models, %d named players in %s\n", movieNumPool, movieNumFixed, cg_movieModels.string );
}

static qboolean CG_Movie_IsStock( const char *model ) {
	int i;
	for ( i = 0; i < (int)ARRAY_LEN( movieStockModels ); i++ ) {
		if ( !Q_stricmp( model, movieStockModels[i] ) ) {
			return qtrue;
		}
	}
	return !CG_Movie_ModelInstalled( model );	// not installed: drawn as kyle otherwise
}

// FNV-1a over the name without colour codes or case, so a player keeps one model across clips.
static unsigned CG_Movie_NameHash( const char *name ) {
	char clean[MAX_NETNAME];
	unsigned h = 2166136261u;
	const char *s;
	Q_strncpyz( clean, name, sizeof( clean ) );
	Q_StripColor( clean );
	for ( s = clean; *s; s++ ) {
		h = ( h ^ (unsigned char)tolower( (unsigned char)*s ) ) * 16777619u;
	}
	return h;
}

// Each client's pick: kept while its name stays the same, so a name or team change elsewhere does not reshuffle.
static struct {
	char name[MAX_NETNAME];
	int pick;	// index into moviePool, -1 none
	char fixed[MAX_QPATH];	// the model of the "name = model" line this client was given ("" none)
} movieSlot[MAX_CLIENTS];

static qboolean CG_Movie_PickTaken( int clientNum, int pick ) {
	char base[MAX_QPATH], *slash;
	int j;

	Q_strncpyz( base, moviePool[pick], sizeof( base ) );
	slash = strchr( base, '/' );
	if ( slash ) {
		*slash = 0;
	}
	for ( j = 0; j < MAX_CLIENTS; j++ ) {
		if ( j == clientNum || !cgs.clientinfo[j].infoValid ) {
			continue;
		}
		if ( movieSlot[j].name[0] && ( movieSlot[j].pick == pick || !Q_stricmp( movieSlot[j].fixed, base ) ) ) {
			return qtrue;
		}
		// a player who brought a non-stock model keeps it; do not hand that model out again
		if ( !movieSlot[j].name[0] && !Q_stricmp( cgs.clientinfo[j].modelName, base ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

// Called for each client's info; returns qtrue when it set newInfo's model and skin. No two players share a model
// while the list has enough; the first choice is by name, so a player tends to keep one model across clips.
qboolean CG_Movie_PickModel( int clientNum, clientInfo_t *newInfo, const char *configModel ) {
	char model[MAX_QPATH], *slash, clean[MAX_NETNAME];
	const char *pick;
	int k, idx;

	if ( !cg_movie.integer || !cg_movieModels.string[0] || clientNum < 0 || clientNum >= MAX_CLIENTS ) {
		return qfalse;
	}
	CG_Movie_ReadPool();
	Q_strncpyz( clean, newInfo->name, sizeof( clean ) );
	Q_StripColor( clean );
	movieSlot[clientNum].fixed[0] = 0;
	for ( k = 0; k < movieNumFixed; k++ ) {	// a named player ("@pov": the demo's own player, "#N": client N)
		if ( Q_stricmp( movieFixedName[k], clean ) &&
			( Q_stricmp( movieFixedName[k], "@pov" ) || clientNum != cg.clientNum ) &&
			( movieFixedName[k][0] != '#' || atoi( movieFixedName[k] + 1 ) != clientNum ) ) {
			continue;
		}
		Q_strncpyz( movieSlot[clientNum].name, clean, sizeof( movieSlot[clientNum].name ) );
		movieSlot[clientNum].pick = -1;
		Q_strncpyz( movieSlot[clientNum].fixed, movieFixedModel[k], sizeof( movieSlot[clientNum].fixed ) );
		slash = strchr( movieSlot[clientNum].fixed, '/' );
		if ( slash ) {
			*slash = 0;
		}
		trap->Print( "movie: client %d %s -> %s (named)\n", clientNum, clean, movieFixedModel[k] );
		Q_strncpyz( newInfo->modelName, movieFixedModel[k], sizeof( newInfo->modelName ) );
		slash = strchr( newInfo->modelName, '/' );
		if ( slash ) {
			*slash = 0;
			Q_strncpyz( newInfo->skinName, slash + 1, sizeof( newInfo->skinName ) );
		} else {
			Q_strncpyz( newInfo->skinName, "default", sizeof( newInfo->skinName ) );
		}
		return qtrue;
	}
	if ( !movieNumPool ) {
		return qfalse;
	}
	Q_strncpyz( model, configModel, sizeof( model ) );
	slash = strchr( model, '/' );
	if ( slash ) {
		*slash = 0;
	}
	if ( model[0] && !CG_Movie_IsStock( model ) ) {
		movieSlot[clientNum].name[0] = 0;
		return qfalse;
	}
	if ( movieSlot[clientNum].name[0] && !Q_stricmp( movieSlot[clientNum].name, clean ) &&
		movieSlot[clientNum].pick >= 0 && movieSlot[clientNum].pick < movieNumPool &&
		!CG_Movie_PickTaken( clientNum, movieSlot[clientNum].pick ) ) {
		idx = movieSlot[clientNum].pick;
	} else {
		idx = CG_Movie_NameHash( newInfo->name ) % movieNumPool;
		for ( k = 0; k < movieNumPool; k++ ) {
			int t = ( idx + k * 7 ) % movieNumPool;	// a stride, so neighbours in the list are not handed out in order
			if ( movieNumPool % 7 == 0 ) {
				t = ( idx + k ) % movieNumPool;
			}
			if ( !CG_Movie_PickTaken( clientNum, t ) ) {
				idx = t;
				break;
			}
		}
		Q_strncpyz( movieSlot[clientNum].name, clean, sizeof( movieSlot[clientNum].name ) );
		movieSlot[clientNum].pick = idx;
	}
	pick = moviePool[idx];
	trap->Print( "movie: client %d %s -> %s\n", clientNum, clean, pick );
	Q_strncpyz( newInfo->modelName, pick, sizeof( newInfo->modelName ) );
	slash = strchr( newInfo->modelName, '/' );
	if ( slash ) {
		*slash = 0;
		Q_strncpyz( newInfo->skinName, slash + 1, sizeof( newInfo->skinName ) );
	} else {
		Q_strncpyz( newInfo->skinName, "default", sizeof( newInfo->skinName ) );
	}
	return qtrue;
}

/*
====================
Kill feed and beep
====================
*/

#define MOVIE_FEED_LINES 6
typedef struct {
	char text[256];
	int time;
} movieFeedLine_t;
static movieFeedLine_t movieFeed[MOVIE_FEED_LINES];
static int movieFeedNext;

/*
====================
Limbs and meat

A demo has no server, so the g_gore parts (G_GoreDeath: limbs thrown off explosive kills, the saber's cut, meat
chunks via EV_GIB_PLAYER) were never recorded. These are made here instead: each limb is a client-side centity_t
shaped like the server's playerlimb entity (ET_GENERAL, G2_MODEL_PART), drawn through CG_General's own limb code
(which copies the corpse's ghoul2, keeps the limb and caps the stump), and moved by a small bounce simulation.
====================
*/

#define MOVIE_MAX_LIMBS 36
typedef struct {
	qboolean active;
	centity_t cent;
	vec3_t org, vel, ang, spin;
	qboolean resting;
	int dieTime;
	int seq;	// spawn order: a body's pieces are cut in it (each copies the body with the earlier ones gone)
} movieLimb_t;
static movieLimb_t movieLimbs[MOVIE_MAX_LIMBS];
static int movieLimbsTime, movieLimbSeq;

static void CG_Movie_FreeLimb( movieLimb_t *l ) {
	if ( l->cent.ghoul2 && trap->G2_HaveWeGhoul2Models( l->cent.ghoul2 ) ) {
		trap->G2API_CleanGhoul2Models( &l->cent.ghoul2 );
	}
	l->cent.ghoul2 = NULL;
	l->active = qfalse;
}

static qboolean CG_Movie_Explosive( int mod ) {
	switch ( mod ) {	// as g_combat.c G_GoreExplosive
	case MOD_REPEATER_ALT_SPLASH:
	case MOD_FLECHETTE_ALT_SPLASH:
	case MOD_ROCKET:
	case MOD_ROCKET_SPLASH:
	case MOD_ROCKET_HOMING:
	case MOD_ROCKET_HOMING_SPLASH:
	case MOD_THERMAL:
	case MOD_THERMAL_SPLASH:
	case MOD_TRIP_MINE_SPLASH:
	case MOD_TIMED_MINE_SPLASH:
	case MOD_DET_PACK_SPLASH:
	case MOD_CONC:
		return qtrue;
	default:
		return qfalse;
	}
}

/*
Converted models (no stock cap surfaces) keep their surfaces flat under one root, named by region: head, head_1..n
(hair, face), torso_1.., hips_1.., r_leg_1.. and often no arm or left-leg surface at all. The stock cut takes a root
surface and its descendants, so on them it took one surface (the rest of the hair stayed on the body and was copied
into the next piece: two heads of hair), or, for a part the model lacks, the whole body. Others (cp_evelyn) are
hierarchical without caps, where the stock subtree is already right. Here a piece takes what the stock cut hid on the
body plus every surface named for its part (the name, or the name followed by '_'), of what the body showed before
the cut, and the body hides them; a piece that takes nothing is dropped. Whatever is left (hips...) stays on the body.
*/
#define MOVIE_SURF_OFF 0x00000002	// G2SURFACEFLAG_OFF (rd-common/mdx_format.h)

static qboolean CG_Movie_SurfIn( const char *name, const char *const *prefixes ) {
	for ( ; *prefixes; prefixes++ ) {
		size_t n = strlen( *prefixes );
		if ( !Q_stricmpn( name, *prefixes, (int)n ) && ( name[n] == '\0' || name[n] == '_' ) ) {
			return qtrue;
		}
	}
	return qfalse;
}

static qboolean CG_Movie_FlatModel( void *ghoul2 ) {
	return trap->G2API_GetSurfaceRenderStatus( ghoul2, 0, "torso_cap_head" ) < 0 ? qtrue : qfalse;
}

// the body's surfaces and which of them showed, taken just before the stock cut
#define MOVIE_MAX_SURFS 1024	// a model's surfaces the piece split can see (converted GLMs run past 128)
static char movieSnapNames[MOVIE_MAX_SURFS][MAX_QPATH];
static qboolean movieSnapShown[MOVIE_MAX_SURFS];
static int movieSnapCount;

static void CG_Movie_SnapBody( void *ghoul2 ) {
	int s;

	movieSnapCount = 0;
	for ( s = 0; s < MOVIE_MAX_SURFS; s++ ) {
		trap->G2API_GetSurfaceName( ghoul2, s, 0, movieSnapNames[s] );
		if ( !movieSnapNames[s][0] ) {
			break;
		}
		movieSnapShown[s] = ( movieSnapNames[s][0] != '*'
			&& !( trap->G2API_GetSurfaceRenderStatus( ghoul2, 0, movieSnapNames[s] ) & MOVIE_SURF_OFF ) ) ? qtrue : qfalse;
		movieSnapCount++;
	}
}

// qfalse: the piece has no surface on this model (drop it). A piece owns what the stock cut took from the body
// (its subtree, which on a hierarchical model is already right) plus what is named for its part, of what the body
// showed before the cut; it shows only that, and the body hides it.
static qboolean CG_Movie_GroupCut( centity_t *piece, centity_t *body, int part ) {
	static const char *const head[] = { "head", NULL };
	static const char *const larm[] = { "l_arm", "l_hand", NULL };
	static const char *const rarm[] = { "r_arm", "r_hand", NULL };
	static const char *const torso[] = { "torso", "l_arm", "l_hand", "r_arm", "r_hand", NULL };	// arms the model has no surface for go with it
	static const char *const lleg[] = { "l_leg", NULL };
	static const char *const rleg[] = { "r_leg", NULL };
	const char *const *group;
	char root[MAX_QPATH];
	static qboolean mine[MOVIE_MAX_SURFS];
	int count = movieSnapCount, taken = 0, bySubtree = 0, s;
	char (*names)[MAX_QPATH] = movieSnapNames;

	switch ( part ) {
	case G2_MODELPART_HEAD: group = head; break;
	case G2_MODELPART_LARM: group = larm; break;
	case G2_MODELPART_RARM: group = rarm; break;
	case G2_MODELPART_WAIST: group = torso; break;
	case G2_MODELPART_LLEG: group = lleg; break;
	default: group = rleg; break;
	}
	if ( !count ) {
		return qfalse;
	}
	for ( s = 0; s < count; s++ ) {
		mine[s] = qfalse;
		if ( !movieSnapShown[s] ) {
			continue;	// gone with an earlier piece, or never shown
		}
		if ( trap->G2API_GetSurfaceRenderStatus( body->ghoul2, 0, names[s] ) & MOVIE_SURF_OFF ) {
			mine[s] = qtrue;	// the stock cut hid it: its subtree
			bySubtree++;
		} else if ( CG_Movie_SurfIn( names[s], group ) ) {
			mine[s] = qtrue;
		}
		if ( mine[s] ) {
			taken++;
		}
	}
	if ( !taken ) {
		return qfalse;
	}
	Q_strncpyz( root, names[0], sizeof( root ) );	// surface 0 is the hierarchy's root
	trap->G2API_SetRootSurface( piece->ghoul2, 0, root );
	for ( s = 0; s < count; s++ ) {	// OFF, not NODESCENDANTS: a piece's surfaces can sit under one that is not
		if ( names[s][0] == '*' ) {
			continue;
		}
		trap->G2API_SetSurfaceOnOff( piece->ghoul2, names[s], mine[s] ? 0 : MOVIE_SURF_OFF );
		if ( mine[s] ) {
			trap->G2API_SetSurfaceOnOff( body->ghoul2, names[s], MOVIE_SURF_OFF );
		}
	}
	if ( cg_goreDebug.integer ) {
		Com_Printf( "gore: movie piece %d of client %d: %d of %d surfaces (%d by subtree)\n", part,
			body->currentState.number, taken, count, bySubtree );
		for ( s = 0; s < count; s++ ) {
			if ( mine[s] ) {
				Com_Printf( "gore:   %s\n", names[s] );
			}
		}
	}
	return qtrue;
}

static void CG_Movie_SpawnLimb( int victim, int part, const vec3_t from, float force ) {
	centity_t *body = &cg_entities[victim];
	movieLimb_t *l = NULL;
	vec3_t fwd, right, dir;
	int i, oldest = 0;

	for ( i = 0; i < MOVIE_MAX_LIMBS; i++ ) {
		if ( !movieLimbs[i].active ) {
			l = &movieLimbs[i];
			break;
		}
		if ( movieLimbs[i].dieTime < movieLimbs[oldest].dieTime ) {
			oldest = i;
		}
	}
	if ( !l ) {
		l = &movieLimbs[oldest];
		CG_Movie_FreeLimb( l );
	}
	i = l - movieLimbs;
	memset( l, 0, sizeof( *l ) );
	l->active = qtrue;
	l->seq = ++movieLimbSeq;
	l->dieTime = cg.time + Q_irand( 10000, 14000 );

	{
		vec3_t yaw = { 0, 0, 0 };
		yaw[YAW] = body->lerpAngles[YAW];
		AngleVectors( yaw, fwd, right, NULL );
	}
	VectorCopy( body->lerpOrigin, l->org );
	switch ( part ) {	// roughly where the cut is on a standing body
	case G2_MODELPART_HEAD: l->org[2] += 26; break;
	case G2_MODELPART_WAIST: l->org[2] += 8; break;
	case G2_MODELPART_LARM: VectorMA( l->org, -10, right, l->org ); l->org[2] += 12; break;
	case G2_MODELPART_RARM: VectorMA( l->org, 10, right, l->org ); l->org[2] += 12; break;
	case G2_MODELPART_LLEG: VectorMA( l->org, -5, right, l->org ); l->org[2] -= 10; break;
	default: VectorMA( l->org, 5, right, l->org ); l->org[2] -= 10; break;
	}
	VectorSubtract( l->org, from, dir );
	dir[2] = 0.0f;
	if ( VectorNormalize( dir ) < 0.001f ) {
		VectorSet( dir, flrand( -1.0f, 1.0f ), flrand( -1.0f, 1.0f ), 0.0f );
		VectorNormalize( dir );
	}
	VectorScale( dir, force * flrand( 0.7f, 1.2f ), l->vel );
	l->vel[0] += flrand( -0.3f, 0.3f ) * force;
	l->vel[1] += flrand( -0.3f, 0.3f ) * force;
	l->vel[2] += force * flrand( 0.5f, 0.9f );
	VectorSet( l->ang, 0, body->lerpAngles[YAW], 0 );
	VectorSet( l->spin, flrand( -540, 540 ), flrand( -360, 360 ), flrand( -540, 540 ) );

	l->cent.currentState.number = ENTITYNUM_MAX_NORMAL - 2 - i;	// a key for the gore trails, clear of real entities
	l->cent.currentState.eType = ET_GENERAL;
	l->cent.currentState.weapon = G2_MODEL_PART;
	l->cent.currentState.modelGhoul2 = part;
	l->cent.currentState.modelindex = victim;
	l->cent.currentState.g2radius = 200;
	l->cent.currentState.customRGBA[0] = l->cent.currentState.customRGBA[1] = 255;
	l->cent.currentState.customRGBA[2] = l->cent.currentState.customRGBA[3] = 255;
	l->cent.bolt4 = -1;
	VectorCopy( l->org, l->cent.lerpOrigin );
	VectorCopy( l->org, l->cent.turAngles );
	VectorCopy( l->ang, l->cent.lerpAngles );
}

// cg_movieShellDebug: which extra passes (shells, tints) a player's body gets, and a switch to drop them all.
qboolean CG_Movie_SkipShell( const centity_t *cent, const char *what ) {
	static int last[MAX_GENTITIES / 64 + MAX_CLIENTS][12];
	static const char *names[12] = { "teampower", "rage", "sightbubble", "shieldveh", "protect", "absorb", "jedimaster",
		"sightshell", "electric", "shieldhit", NULL, NULL };
	int n = cent->currentState.number, k;

	if ( !cg_movie.integer || !cg_movieShellDebug.integer ) {
		return qfalse;
	}
	for ( k = 0; names[k] && strcmp( names[k], what ); k++ ) {
	}
	if ( n >= 0 && n < MAX_CLIENTS && names[k] && cg.time - last[n][k] > 1000 ) {
		last[n][k] = cg.time;
		Com_Printf( "shell: client %d %s%s\n", n, what, cg_movieShellDebug.integer >= 2 ? " (skipped)" : "" );
	}
	return cg_movieShellDebug.integer >= 2 ? qtrue : qfalse;
}

// An air: another player's projectile hit the victim directly (not splash, not hitscan) while the victim was off the
// ground with at least cg_movieAirHeight clear under the feet (a ground hop is not an air).
qboolean CG_Movie_Air( int target, int attacker, int mod ) {
	const centity_t *body;
	trace_t tr;
	vec3_t start, end;
	int ground;

	if ( !cg_movie.integer || !cg.snap || target < 0 || target >= MAX_CLIENTS || attacker < 0 || attacker >= MAX_CLIENTS
		|| attacker == target ) {
		return qfalse;
	}
	switch ( mod ) {
	case MOD_BRYAR_PISTOL:
	case MOD_BRYAR_PISTOL_ALT:
	case MOD_BLASTER:
	case MOD_BOWCASTER:
	case MOD_REPEATER:
	case MOD_REPEATER_ALT:
	case MOD_DEMP2:
	case MOD_FLECHETTE:
	case MOD_ROCKET:
	case MOD_ROCKET_HOMING:
	case MOD_THERMAL:
	case MOD_CONC:
		break;
	default:
		return qfalse;
	}
	body = &cg_entities[target];
	ground = target == cg.snap->ps.clientNum ? cg.snap->ps.groundEntityNum : body->currentState.groundEntityNum;
	if ( ground != ENTITYNUM_NONE ) {
		return qfalse;
	}
	VectorCopy( body->lerpOrigin, start );
	start[2] += DEFAULT_MINS_2;	// the feet
	VectorCopy( start, end );
	end[2] -= cg_movieAirHeight.value;
	CG_Trace( &tr, start, NULL, NULL, end, target, MASK_PLAYERSOLID );
	return ( tr.fraction >= 1.0f && !tr.startsolid ) ? qtrue : qfalse;
}

// Demo kills: what the server's g_gore would have done (g_combat.c G_GoreDeath, G_CheckForDismemberment).
static vec3_t	movieBlastCentre[MAX_CLIENTS];	// where the last air on each client burst, and when
static int		movieBlastTime[MAX_CLIENTS];

static void CG_Movie_Gore( int target, int attacker, int mod ) {
	int parts[5] = { G2_MODELPART_HEAD, G2_MODELPART_LARM, G2_MODELPART_RARM, G2_MODELPART_LLEG, G2_MODELPART_RLEG };
	centity_t *body;
	vec3_t from;
	int i, n;

	if ( !cg_movieGore.integer || !cg_gore.integer || target < 0 || target >= MAX_CLIENTS ) {
		return;
	}
	body = &cg_entities[target];
	if ( !body->ghoul2 || body->localAnimIndex > 1 ) {	// humanoids only, as the server
		return;
	}
	if ( attacker >= 0 && attacker < MAX_CLIENTS && attacker != target ) {
		VectorCopy( cg_entities[attacker].lerpOrigin, from );
	} else {
		VectorCopy( body->lerpOrigin, from );
	}
	for ( i = 4; i > 0; i-- ) {
		int j = Q_irand( 0, i ), t = parts[i];
		parts[i] = parts[j];
		parts[j] = t;
	}
	if ( CG_Movie_Air( target, attacker, mod ) ) {
		// an air (owner 2026-11-29: gibs only on airs) takes the body apart: head, arms and torso, then both legs (the hips stay as the last piece),
		// each thrown out from the blast; the chunks are the flesh between them. Cut in this order, each piece copies
		// the body with the earlier ones gone, so no part is drawn twice.
		static const int blast[6] = { G2_MODELPART_HEAD, G2_MODELPART_LARM, G2_MODELPART_RARM, G2_MODELPART_WAIST,
			G2_MODELPART_LLEG, G2_MODELPART_RLEG };
		vec3_t centre, toward;
		VectorCopy( body->lerpOrigin, centre );
		VectorSubtract( from, centre, toward );	// the blast centre: a little toward the attacker, so the pieces burst out and away
		toward[2] = 0.0f;
		if ( VectorNormalize( toward ) > 0.001f ) {
			VectorMA( centre, 14.0f, toward, centre );
		}
		for ( i = 0; i < 6; i++ ) {
			CG_Movie_SpawnLimb( target, blast[i], centre, flrand( 220.0f, 320.0f ) * cg_movieGibSpeed.value );
		}
		VectorCopy( centre, movieBlastCentre[target] );	// the kill cam settles on it
		movieBlastTime[target] = cg.time;
		// the meat chunks: bigger, more and faster than in play, so they fly clear of the explosion and read over it
		n = 4;
		CG_Gore_GibEx( target, body->lerpOrigin, n, 1.5f, cg_movieGibScale.value, cg_movieGibSpeed.value );
	} else if ( mod == MOD_SABER || mod == MOD_MELEE ) {
		if ( mod == MOD_SABER || Q_irand( 0, 1 ) ) {
			CG_Movie_SpawnLimb( target, parts[0], from, flrand( 60.0f, 120.0f ) );
		}
	}
}

void CG_Movie_AddLimbs( void ) {
	static const vec3_t mins = { -4, -4, -3 }, maxs = { 4, 4, 4 };
	float dt;
	int i;

	if ( cg.time < movieLimbsTime ) {	// a new map or a restarted demo
		for ( i = 0; i < MOVIE_MAX_LIMBS; i++ ) {
			if ( movieLimbs[i].active ) {
				CG_Movie_FreeLimb( &movieLimbs[i] );
			}
		}
	}
	dt = Com_Clamp( 0.0f, 0.1f, ( cg.time - movieLimbsTime ) * 0.001f );
	movieLimbsTime = cg.time;

	// in spawn order, so a body's pieces are cut head, arms, torso, legs (CG_General cuts a piece the first frame
	// it is drawn, copying the body as it is then)
	{
		int order[MOVIE_MAX_LIMBS], count = 0, k, m;
		for ( i = 0; i < MOVIE_MAX_LIMBS; i++ ) {
			if ( movieLimbs[i].active ) {
				for ( k = count; k > 0 && movieLimbs[order[k - 1]].seq > movieLimbs[i].seq; k-- ) {
					order[k] = order[k - 1];
				}
				order[k] = i;
				count++;
			}
		}
		for ( m = 0; m < count; m++ ) {
		movieLimb_t *l = &movieLimbs[order[m]];
		if ( cg.time > l->dieTime || cg_entities[l->cent.currentState.modelindex].currentState.eFlags & EF_NODRAW ) {
			CG_Movie_FreeLimb( l );
			continue;
		}
		if ( !l->resting && dt > 0.0f ) {
			trace_t tr;
			vec3_t end;
			l->vel[2] -= 800.0f * dt;
			VectorMA( l->org, dt, l->vel, end );
			CG_Trace( &tr, l->org, mins, maxs, end, ENTITYNUM_NONE, MASK_SOLID );
			if ( tr.startsolid ) {
				l->resting = qtrue;
				VectorClear( l->vel );
			} else if ( tr.fraction < 1.0f ) {
				float d = DotProduct( l->vel, tr.plane.normal );
				VectorCopy( tr.endpos, l->org );
				VectorMA( l->vel, -2.0f * d, tr.plane.normal, l->vel );
				VectorScale( l->vel, 0.35f, l->vel );
				VectorScale( l->spin, 0.5f, l->spin );
				if ( tr.plane.normal[2] > 0.7f && VectorLength( l->vel ) < 60.0f ) {
					l->resting = qtrue;
					VectorClear( l->vel );
				}
			} else {
				VectorCopy( end, l->org );
			}
			if ( !l->resting ) {
				VectorMA( l->ang, dt, l->spin, l->ang );
			}
		}
		VectorCopy( l->org, l->cent.lerpOrigin );
		VectorCopy( l->ang, l->cent.lerpAngles );
		VectorCopy( l->vel, l->cent.currentState.pos.trDelta );	// the blood trail runs while it moves
		{
			const qboolean wasCut = l->cent.ghoul2 ? qtrue : qfalse;
			centity_t *owner = &cg_entities[l->cent.currentState.modelindex];
			qboolean flat = ( !wasCut && owner->ghoul2 && CG_Movie_FlatModel( owner->ghoul2 ) ) ? qtrue : qfalse;
			if ( flat ) {
				CG_Movie_SnapBody( owner->ghoul2 );
			}
			CG_DrawGeneralEntity( &l->cent );
			if ( !wasCut && l->cent.ghoul2 ) {
				if ( cg_goreDebug.integer ) {
					Com_Printf( "gore: movie piece %d cut from client %d (seq %d)%s\n", l->cent.currentState.modelGhoul2,
						l->cent.currentState.modelindex, l->seq, flat ? ", converted model" : "" );
				}
				if ( flat && !CG_Movie_GroupCut( &l->cent, owner, l->cent.currentState.modelGhoul2 ) ) {
					CG_Movie_FreeLimb( l );	// the model has no such part
					continue;
				}
			}
		}
		}
	}
}

void CG_Movie_Obituary( const char *text, int target, int attacker, int mod ) {
	movieFeedLine_t *l;
	int view;

	if ( !cg_movie.integer ) {
		return;
	}
	l = &movieFeed[movieFeedNext];
	movieFeedNext = ( movieFeedNext + 1 ) % MOVIE_FEED_LINES;
	Q_strncpyz( l->text, text, sizeof( l->text ) );
	l->time = cg.time;

	if ( cg_goreDebug.integer ) {
		Com_Printf( "gore: kill %d -> %d mod %d%s\n", attacker, target, mod,
			CG_Movie_Air( target, attacker, mod ) ? " AIR" : "" );
	}
	CG_Movie_Gore( target, attacker, mod );

	view = cg.snap ? cg.snap->ps.clientNum : cg.clientNum;
	if ( cg_movieKillLog.integer && attacker == view && target != attacker && target >= 0 && target < MAX_CLIENTS ) {
		Com_Printf( "movie kill: %d %d %d %d %d\n", cg.time, target, attacker, mod, CG_Movie_Air( target, attacker, mod ) ? 1 : 0 );
		{	// the victim's name, for the recorder's per-clip victim models ("#N = model")
			char vname[MAX_NETNAME];
			Q_strncpyz( vname, cgs.clientinfo[target].name, sizeof( vname ) );
			Q_StripColor( vname );
			Com_Printf( "movie victim: %d %s\n", target, vname );
		}
	}
	if ( attacker == view && target != attacker && cg_movieKillSound.string[0] ) {
		sfxHandle_t s = trap->S_RegisterSound( cg_movieKillSound.string );
		if ( s ) {	// on two channels: twice as loud, over the fight
			trap->S_StartLocalSound( s, CHAN_LOCAL_SOUND );
			trap->S_StartLocalSound( s, CHAN_ANNOUNCER );
		}
	}
}

// A map change or demo restart moves cg.time backwards: forget the old lines.
static void CG_Movie_DrawFeed( void ) {
	const float scale = 0.65f;
	const int life = cg_movieFeedTime.integer;
	float y = 12.0f;
	int i;

	if ( life <= 0 ) {
		return;
	}

	for ( i = 0; i < MOVIE_FEED_LINES; i++ ) {
		movieFeedLine_t *l = &movieFeed[( movieFeedNext + i ) % MOVIE_FEED_LINES];
		int age = cg.time - l->time;
		vec4_t c = { 1.0f, 1.0f, 1.0f, 1.0f };
		if ( !l->text[0] ) {
			continue;
		}
		if ( age < 0 || age > life ) {
			if ( age < 0 ) {
				l->text[0] = 0;
			}
			continue;
		}
		if ( age > life - 500 ) {
			c[3] = ( life - age ) / 500.0f;
		}
		CG_Text_Paint( 30, y, scale, c, l->text, 0, 0, ITEM_TEXTSTYLE_OUTLINED, FONT_SMALL );
		y += CG_Text_Height( l->text, scale, FONT_SMALL ) + 6.0f;
	}
}

void CG_Movie_Draw2D( void ) {
	CG_Movie_DrawFeed();
}

// cg_movieGlow: every other player gets an outline in their team's colour (red, blue; enemies red outside team games),
// so a fighter far down a corridor still reads against a busy map. The model is drawn again a little larger with
// xen_movie/outline (two-sided, additive), pushed behind the body (cg_movieGlowPush) so only a rim past its silhouette
// shows; at full strength the grade turned that rim white, so 0.4 keeps the team colour (2026-11-30). The
// growth scales with distance (cg_movieGlowSize per 1000 u) so a far player keeps a visible rim; teammates take
// cg_movieGlowTeam of the strength. The renderer skips the model's hair cards under it (r_g2ShellCutouts 0).
void CG_Movie_AddGlow( const centity_t *cent, const clientInfo_t *ci, const refEntity_t *body ) {
	static qhandle_t glowShader;
	refEntity_t g;
	int n = cent->currentState.number;
	float strength, dist, s;
	byte col[3];

	if ( !cg_movie.integer || cg_movieGlow.value <= 0.0f || n < 0 || n >= MAX_CLIENTS || !cg.snap ) {
		return;
	}
	if ( n == cg.snap->ps.clientNum || ci->team == TEAM_SPECTATOR ) {
		return;
	}
	if ( CG_Movie_KillCamShot() ) {	// the kill cam's close shot needs no outline to find anyone
		return;
	}
	if ( !glowShader ) {
		glowShader = trap->R_RegisterShader( "xen_movie/glow" );
	}
	strength = cg_movieGlow.value;
	if ( !CG_IsEnemyClient( n, ci->team ) ) {
		strength *= cg_movieGlowTeam.value;
	}
	if ( strength <= 0.0f ) {
		return;
	}
	if ( ci->team == TEAM_BLUE ) {
		col[0] = 40; col[1] = 120; col[2] = 255;
	} else {	// red team, or an enemy outside team games
		col[0] = 255; col[1] = 40; col[2] = 30;
	}
	g = *body;
	g.customShader = glowShader;
	g.renderfx &= ~( RF_RGB_TINT | RF_FORCE_ENT_ALPHA );
	g.shaderRGBA[0] = (byte)Com_Clamp( 0, 255, col[0] * strength );
	g.shaderRGBA[1] = (byte)Com_Clamp( 0, 255, col[1] * strength );
	g.shaderRGBA[2] = (byte)Com_Clamp( 0, 255, col[2] * strength );
	g.shaderRGBA[3] = 255;
	dist = Distance( cg.refdef.vieworg, g.origin );
	s = 1.0f + Com_Clamp( 0.015f, 0.08f, cg_movieGlowSize.value * dist / 1000.0f );	// a thin rim: past 8% a far player read as a halo, a blob (owner 2026-11-29)
	if ( !g.modelScale[0] && !g.modelScale[1] && !g.modelScale[2] ) {
		g.modelScale[0] = g.modelScale[1] = g.modelScale[2] = 1.0f;
	}
	if ( cg_movieGlowPush.value > 0.0f ) {
		// two-sided and pushed behind the body along the view, grown to keep its size on screen: the body hides it
		// everywhere but a rim past the silhouette. The back-face hull alone lit whole surfaces of converted models
		// (single-sided cloth, flipped windings) white: Lucy, Yor's cape, a leg of 2B (owner 2026-11-29, f0625)
		static qhandle_t outlineShader;
		vec3_t away;
		const float push = cg_movieGlowPush.value;
		if ( !outlineShader ) {
			outlineShader = trap->R_RegisterShader( "xen_movie/outline" );
		}
		g.customShader = outlineShader;
		VectorSubtract( g.origin, cg.refdef.vieworg, away );
		VectorNormalize( away );
		s *= ( dist + push ) / ( dist > 1.0f ? dist : 1.0f );
		VectorMA( g.origin, push, away, g.origin );
	}
	VectorScale( g.modelScale, s, g.modelScale );
	g.origin[2] -= ( s - 1.0f ) * 24.0f;	// grow about the waist, not the feet
	ScaleModelAxis( &g );
	trap->R_AddRefEntityToScene( &g );
}

/*
=================
kill cam (cg_movieKillCam)

A demo cannot look ahead, so the clip's kills come in cg_movieKills from a first pass (cg_movieKillLog). Around
each one the camera leaves the third-person view for a close shot of the victim: cg_movieKillLead ms before the hit
to cg_movieKillHold ms after, easing over MOVIE_KC_RAMP ms when the victim is near and cutting when far (a swoop
across the map passes through walls). Time slows to cg_movieKillSlow across the hit. A projectile's kill shows the
shot too (cg_movieKillChase): the game's view until it is fired, then a ride behind it to the victim at
cg_movieKillChaseSlow, handing over to the victim's shot just before the hit. Display only.
=================
*/
#define MOVIE_KC_MAX		32
#define MOVIE_KC_RAMP		350.0f
#define MOVIE_KC_CUT		400.0f	// the shot's camera this far from the game's: cut instead of easing
#define MOVIE_KC_SLOW_IN	250		// ms before the hit the slow motion starts
#define MOVIE_KC_SLOW_OUT	900		// ms after the hit it ends

#define MOVIE_KC_CHASE_MIN	200		// a shorter flight is not ridden (the shot would only flash past)
#define MOVIE_KC_CHASE_IN	150.0f	// at most this many ms from the game's camera onto the projectile (30% of a short flight)
#define MOVIE_KC_HANDOFF	250.0f	// at most this many ms before the hit the ride hands over to the victim's shot (35%)
#define MOVIE_KC_CHASE_BACK	110.0f	// the ride's camera: this far behind the projectile (closer, its glow fills the frame)
#define MOVIE_KC_CHASE_UP	30.0f	// and this far above its line

typedef struct {
	int		time;
	int		victim;
	int		air;	// an air: the body bursts, so the shot stays on the point of impact
	int		missile;	// the killing projectile's entity (0: none known) and its launch time
	int		fired;
} movieKill_t;

static movieKill_t	movieKills[MOVIE_KC_MAX];
static int			movieNumKills;
static char			movieKillsParsed[MAX_CVAR_VALUE_STRING] = "\x01";
static float		movieKcScale = 1.0f;
static int			movieKcVictim = -1;
static vec3_t		movieKcPoint;
static vec3_t		movieKcDir;
static int			movieKcShotTime = -1;

// The log pass names the projectile behind each hit on a player: its entity and launch time (the trajectory's base
// time when it was first seen; a homing rocket rebases its trajectory as it turns, a bounce as it bounces)
static int			movieMissileFired[MAX_GENTITIES];
static int			movieMissileSeenAt[MAX_GENTITIES];

void CG_Movie_MissileSeen( const centity_t *cent ) {
	const int n = cent->currentState.number;

	if ( !cg_movieKillLog.integer || n < MAX_CLIENTS || n >= MAX_GENTITIES || cent->currentState.pos.trType == TR_STATIONARY ) {
		return;
	}
	if ( !movieMissileSeenAt[n] || cg.time < movieMissileSeenAt[n] || cg.time - movieMissileSeenAt[n] > 500 ) {
		movieMissileFired[n] = cent->currentState.pos.trTime;
	}
	movieMissileSeenAt[n] = cg.time;
}

void CG_Movie_MissileHit( int missile, int victim ) {
	if ( !cg_movieKillLog.integer || missile < MAX_CLIENTS || missile >= MAX_GENTITIES || victim < 0 || victim >= MAX_CLIENTS ) {
		return;
	}
	if ( movieMissileSeenAt[missile] && cg.time >= movieMissileSeenAt[missile] && cg.time - movieMissileSeenAt[missile] <= 500 ) {
		Com_Printf( "movie hit: %d %d %d %d\n", cg.time, victim, missile, movieMissileFired[missile] );
	}
	movieMissileSeenAt[missile] = 0;	// the entity's number goes to the next projectile
}

// where the ride's camera is: behind the projectile along its flight, a little above, short of a wall; false when the
// projectile is not in this frame's snapshot
static qboolean CG_Movie_ChaseCam( const movieKill_t *k, vec3_t cam, vec3_t ang ) {
	const centity_t		*m = &cg_entities[k->missile];
	vec3_t				pos, vel, start, end;
	trace_t				tr;
	static const vec3_t	mins = { -4, -4, -4 }, maxs = { 4, 4, 4 };

	if ( !m->currentValid || m->currentState.eType != ET_MISSILE || m->currentState.pos.trType == TR_STATIONARY ) {
		return qfalse;
	}
	BG_EvaluateTrajectory( &m->currentState.pos, cg.time, pos );
	BG_EvaluateTrajectoryDelta( &m->currentState.pos, cg.time, vel );
	if ( VectorNormalize( vel ) < 1.0f ) {
		return qfalse;
	}
	VectorCopy( pos, start );
	start[2] += MOVIE_KC_CHASE_UP;
	CG_Trace( &tr, pos, mins, maxs, start, k->missile, MASK_SOLID );
	VectorCopy( tr.endpos, start );
	VectorMA( start, -MOVIE_KC_CHASE_BACK, vel, end );
	CG_Trace( &tr, start, mins, maxs, end, k->missile, MASK_SOLID );
	VectorCopy( tr.endpos, cam );
	vectoangles( vel, ang );
	return qtrue;
}

// this frame's view is the kill cam's shot (team icons stay out of it)
qboolean CG_Movie_KillCamShot( void ) {
	return ( movieKcShotTime == cg.time ) ? qtrue : qfalse;
}

static void CG_Movie_ParseKills( void ) {
	const char *s = cg_movieKills.string;

	if ( !strcmp( s, movieKillsParsed ) ) {
		return;
	}
	Q_strncpyz( movieKillsParsed, s, sizeof( movieKillsParsed ) );
	movieNumKills = 0;
	while ( *s && movieNumKills < MOVIE_KC_MAX ) {
		int t, v, air = 0, m = 0, f = 0;

		while ( *s == ' ' ) {
			s++;
		}
		if ( sscanf( s, "%d:%d:%d:%d:%d", &t, &v, &air, &m, &f ) >= 2 && v >= 0 && v < MAX_CLIENTS ) {
			movieKills[movieNumKills].time = t;
			movieKills[movieNumKills].victim = v;
			movieKills[movieNumKills].air = air;
			if ( m < MAX_CLIENTS || m >= MAX_GENTITIES || t - f < MOVIE_KC_CHASE_MIN || t - f > 10000 ) {
				m = 0;
			}
			movieKills[movieNumKills].missile = m;
			movieKills[movieNumKills].fired = m ? f : t;
			movieNumKills++;
		}
		while ( *s && *s != ' ' ) {
			s++;
		}
	}
}

static float CG_Movie_Smooth( float x ) {
	x = Com_Clamp( 0.0f, 1.0f, x );
	return x * x * ( 3.0f - 2.0f * x );
}

// s: the game's speed in the video. The kill list comes from the recorder, so a video is being written, and its
// fixed-rate capture steps the game 1000 / ( cl_aviFrameRate x timescale ) ms per frame (cl_main.cpp): a slower
// game takes the inverse timescale there
static void CG_Movie_SetTimescale( float s ) {
	if ( fabs( s - movieKcScale ) > 0.005f ) {
		movieKcScale = s;
		trap->Cvar_Set( "timescale", va( "%g", 1.0f / s ) );
	}
}

void CG_Movie_KillCam( void ) {
	const movieKill_t	*k = NULL;
	const centity_t		*cent;
	vec3_t				P, dir, cam, start, ang, normAng, chaseCam, chaseAng;
	trace_t				tr;
	float				lead, hold, w, c, slow, scale, fov, x, chaseIn, handoff;
	static const vec3_t	mins = { -6, -6, -6 }, maxs = { 6, 6, 6 };
	int					i;
	qboolean			tracking, ride;

	if ( !cg_movie.integer || !cg_movieKillCam.integer || !cg.snap || !cg_movieKills.string[0] ) {
		CG_Movie_SetTimescale( 1.0f );
		return;
	}
	CG_Movie_ParseKills();
	lead = cg_movieKillLead.value;
	hold = cg_movieKillHold.value;
	for ( i = 0; i < movieNumKills; i++ ) {	// the latest kill whose window holds this moment
		const int from = ( movieKills[i].missile && cg_movieKillChase.integer ) ? movieKills[i].fired : movieKills[i].time - (int)lead;
		if ( cg.time >= from && cg.time <= movieKills[i].time + hold ) {
			k = &movieKills[i];
		}
	}
	if ( !k ) {
		CG_Movie_SetTimescale( 1.0f );
		movieKcVictim = -1;
		return;
	}
	ride = ( k->missile && cg_movieKillChase.integer ) ? qtrue : qfalse;
	chaseIn = Com_Clamp( 60.0f, MOVIE_KC_CHASE_IN, ( k->time - k->fired ) * 0.30f );
	handoff = Com_Clamp( 80.0f, MOVIE_KC_HANDOFF, ( k->time - k->fired ) * 0.35f );

	// slow motion across the hit, and a little while riding the projectile there (the shot's whole flight in view)
	slow = CG_Movie_Smooth( ( cg.time - ( k->time - MOVIE_KC_SLOW_IN ) ) / 150.0f )
		* CG_Movie_Smooth( ( k->time + MOVIE_KC_SLOW_OUT - cg.time ) / 250.0f );
	scale = 1.0f + ( Com_Clamp( 0.05f, 1.0f, cg_movieKillSlow.value ) - 1.0f ) * slow;
	if ( ride ) {
		const float r = CG_Movie_Smooth( ( cg.time - k->fired ) / chaseIn )
			* CG_Movie_Smooth( ( k->time + MOVIE_KC_SLOW_OUT - cg.time ) / 250.0f );
		const float rs = 1.0f + ( Com_Clamp( 0.05f, 1.0f, cg_movieKillChaseSlow.value ) - 1.0f ) * r;
		if ( rs < scale ) {
			scale = rs;
		}
	}
	CG_Movie_SetTimescale( scale );

	// the victim's body, followed with a little lag so the shot does not shake with it; after the kill only while
	// they lie dead where they fell (a respawn moves the client away: the shot stays where the body was), and not at
	// all after an air: the pieces fly from the point of impact and the shot stays on it
	cent = &cg_entities[k->victim];
	VectorCopy( cent->lerpOrigin, P );
	P[2] += 8.0f;
	tracking = qfalse;
	if ( movieKcVictim != k->victim ) {
		movieKcVictim = k->victim;
		VectorCopy( P, movieKcPoint );
		tracking = qtrue;
	} else if ( ( cg.time <= k->time || ( !k->air && ( cent->currentState.eFlags & EF_DEAD ) ) ) && Distance( P, movieKcPoint ) < 200.0f ) {
		// the lag led by the body's velocity: a flying victim (600 u/s) otherwise leaves the point ~70 u behind, and
		// an air's shot then froze short of the burst (owner 2026-11-29: "left of the epicenter")
		const float f = Com_Clamp( 0.0f, 1.0f, cg.frametime / 120.0f );
		for ( i = 0; i < 3; i++ ) {
			movieKcPoint[i] += ( P[i] + cent->currentState.pos.trDelta[i] * 0.12f - movieKcPoint[i] ) * f;
		}
		tracking = qtrue;
	} else if ( k->air && cg.time > k->time && movieBlastTime[k->victim] >= k->time - 150 && movieBlastTime[k->victim] <= k->time + 300
		&& cg.time >= movieBlastTime[k->victim] ) {
		// after an air: settle on where the body burst (the gore's blast centre), raised as the pieces fly up and out
		const float f = Com_Clamp( 0.0f, 1.0f, cg.frametime / 60.0f );
		for ( i = 0; i < 3; i++ ) {
			movieKcPoint[i] += ( movieBlastCentre[k->victim][i] + ( i == 2 ? 40.0f : 0.0f ) - movieKcPoint[i] ) * f;
		}
	}

	// the shot: on the game camera's side of the victim (that side kept once the shot stops following, so it does
	// not orbit the point as the player moves on), a little above, pulled in where a wall is closer
	if ( tracking ) {
		VectorSubtract( cg.refdef.vieworg, movieKcPoint, movieKcDir );
		movieKcDir[2] = 0.0f;
		if ( VectorNormalize( movieKcDir ) < 1.0f ) {
			VectorScale( cg.refdef.viewaxis[0], -1.0f, movieKcDir );
			movieKcDir[2] = 0.0f;
			VectorNormalize( movieKcDir );
		}
	}
	VectorCopy( movieKcDir, dir );
	VectorCopy( movieKcPoint, start );
	start[2] += 20.0f;
	VectorMA( start, cg_movieKillDist.value, dir, cam );
	CG_Trace( &tr, start, mins, maxs, cam, k->victim, MASK_SOLID );
	VectorCopy( tr.endpos, cam );
	VectorSubtract( movieKcPoint, cam, dir );
	vectoangles( dir, ang );

	// a projectile's kill: from the game's camera onto the projectile as it leaves, behind it to the victim, and over
	// to the victim's shot just before the hit
	c = 0.0f;
	if ( ride && CG_Movie_ChaseCam( k, chaseCam, chaseAng ) ) {
		c = CG_Movie_Smooth( ( cg.time - k->fired ) / chaseIn )
			* ( 1.0f - CG_Movie_Smooth( ( cg.time - ( k->time - handoff ) ) / handoff ) );
	}
	if ( c > 0.0f ) {
		VectorCopy( cg.refdef.viewangles, normAng );
		for ( i = 0; i < 3; i++ ) {
			cg.refdef.vieworg[i] += ( chaseCam[i] - cg.refdef.vieworg[i] ) * c;
			cg.refdef.viewangles[i] = LerpAngle( normAng[i], chaseAng[i], c );
		}
		AnglesToAxis( cg.refdef.viewangles, cg.refdef.viewaxis );
		movieKcShotTime = cg.time;
		cg.renderingThirdPerson = qtrue;
	}

	if ( ride ) {
		w = CG_Movie_Smooth( ( cg.time - ( k->time - handoff ) ) / handoff );
	} else {
		w = CG_Movie_Smooth( ( cg.time - ( k->time - lead ) ) / MOVIE_KC_RAMP );
	}
	w *= CG_Movie_Smooth( ( k->time + hold - cg.time ) / MOVIE_KC_RAMP );
	if ( Distance( cam, cg.refdef.vieworg ) > MOVIE_KC_CUT ) {
		w = w > 0.5f ? 1.0f : 0.0f;
	}
	if ( w <= 0.0f ) {
		return;
	}
	movieKcShotTime = cg.time;
	VectorCopy( cg.refdef.viewangles, normAng );
	for ( i = 0; i < 3; i++ ) {
		cg.refdef.vieworg[i] += ( cam[i] - cg.refdef.vieworg[i] ) * w;
		cg.refdef.viewangles[i] = LerpAngle( normAng[i], ang[i], w );
	}
	AnglesToAxis( cg.refdef.viewangles, cg.refdef.viewaxis );
	fov = cg.refdef.fov_x + ( Com_Clamp( 10.0f, 150.0f, cg_movieKillFov.value ) - cg.refdef.fov_x ) * w;
	x = cg.refdef.width / tan( fov / 360.0f * M_PI );
	cg.refdef.fov_x = fov;
	cg.refdef.fov_y = atan2( cg.refdef.height, x ) * 360.0f / M_PI;
	cg.renderingThirdPerson = qtrue;
}

/*
====================
Cloth flag

cg_movieFlag: a carried flag is drawn as models/flags/xen_flag (zz_xen_flag.pk3, tools/movie/make_flag.py): a fabric
banner on a pole, lit like any model (the stock one is drawn additive and glowing by a common shader pack, and a lit
saber in front of it blew out), whose banner the renderer's cloth solver moves from the model's .cloth sidecar. The
model's frame is the flag's whole pose: origin at the pole's foot on the carrier's lower back, +Z up the pole (leaning
back cg_movieFlagLean degrees), +X the carrier's facing. One instance per client and team, so each banner keeps its
own cloth state. The banner and pole are see-through in their own material (alpha-blended, lit; an entity fade,
RF_FORCE_ENT_ALPHA, drew them unlit and washed out). cg_movieFlagLight 0 drops the team-coloured light every carrier casts.
====================
*/

#define MOVIE_FLAG_MODEL "models/flags/xen_flag/model.glm"
static void *movieFlagG2[MAX_CLIENTS][2];
static qhandle_t movieFlagSkin[2];
static qboolean movieFlagMissing;

void CG_Movie_FlagShutdown( void ) {
	int i, t;
	for ( i = 0; i < MAX_CLIENTS; i++ ) {
		for ( t = 0; t < 2; t++ ) {
			if ( movieFlagG2[i][t] && trap->G2_HaveWeGhoul2Models( movieFlagG2[i][t] ) ) {
				trap->G2API_CleanGhoul2Models( &movieFlagG2[i][t] );
			}
			movieFlagG2[i][t] = NULL;
		}
	}
	movieFlagSkin[0] = movieFlagSkin[1] = 0;
	movieFlagMissing = qfalse;
}

// qtrue: the cloth flag was drawn (the caller skips the stock model)
qboolean CG_Movie_Flag( centity_t *cent, qboolean blue ) {
	const int n = cent->currentState.number;
	const int t = blue ? 1 : 0;
	refEntity_t ent;
	clientInfo_t *ci;
	mdxaBone_t boltMatrix;
	vec3_t tAng, boltOrg, fwd, right, up, yawAng;
	float lean;

	if ( !cg_movie.integer || !cg_movieFlag.integer || movieFlagMissing || n < 0 || n >= MAX_CLIENTS
		|| cent->currentState.eType == ET_NPC || !cent->ghoul2 ) {
		return qfalse;
	}
	if ( !movieFlagG2[n][t] ) {
		if ( !movieFlagSkin[t] ) {
			movieFlagSkin[t] = trap->R_RegisterSkin( blue ? "models/flags/xen_flag/model_blue.skin" : "models/flags/xen_flag/model_red.skin" );
		}
		trap->G2API_InitGhoul2Model( &movieFlagG2[n][t], MOVIE_FLAG_MODEL, 0, movieFlagSkin[t], 0, 0, 0 );
		if ( !movieFlagG2[n][t] || !trap->G2_HaveWeGhoul2Models( movieFlagG2[n][t] ) ) {
			trap->Print( S_COLOR_YELLOW "movie: %s is not installed; stock flags\n", MOVIE_FLAG_MODEL );
			movieFlagG2[n][t] = NULL;
			movieFlagMissing = qtrue;
			return qfalse;
		}
	}
	ci = &cgs.clientinfo[n];

	// the pole's foot: the stock flag's lumbar bolt, then back and down from it
	VectorSet( tAng, cent->turAngles[PITCH], cent->turAngles[YAW], cent->turAngles[ROLL] );
	trap->G2API_GetBoltMatrix( cent->ghoul2, 0, ci->bolt_llumbar, &boltMatrix, tAng, cent->lerpOrigin, cg.time, cgs.gameModels, cent->modelScale );
	BG_GiveMeVectorFromMatrix( &boltMatrix, ORIGIN, boltOrg );
	VectorSet( yawAng, 0, cent->lerpAngles[YAW] + cg_movieFlagYaw.value, 0 );
	AngleVectors( yawAng, fwd, right, up );
	VectorMA( boltOrg, -cg_movieFlagBack.value, fwd, boltOrg );
	VectorMA( boltOrg, cg_movieFlagRight.value, right, boltOrg );
	boltOrg[2] -= cg_movieFlagDrop.value;

	memset( &ent, 0, sizeof( ent ) );
	lean = DEG2RAD( cg_movieFlagLean.value );
	// Ghoul2 turns a model a quarter: its +X lands on axis[1], so the facing goes there and axis[0] is the right
	VectorCopy( right, ent.axis[0] );
	VectorScale( fwd, cosf( lean ), ent.axis[1] );
	VectorMA( ent.axis[1], sinf( lean ), up, ent.axis[1] );
	VectorScale( up, cosf( lean ), ent.axis[2] );
	VectorMA( ent.axis[2], -sinf( lean ), fwd, ent.axis[2] );
	{	// a carrier brushing past the camera: the banner would fill the frame (the camera's trace does not see it)
		vec3_t mid;
		VectorMA( boltOrg, 43.0f, ent.axis[2], mid );
		VectorMA( mid, -12.0f, ent.axis[1], mid );
		if ( Distance( mid, cg.refdef.vieworg ) < cg_movieFlagNear.value ) {
			return qtrue;
		}
	}
	VectorCopy( boltOrg, ent.origin );
	VectorCopy( boltOrg, ent.oldorigin );
	VectorCopy( boltOrg, ent.lightingOrigin );
	ent.ghoul2 = movieFlagG2[n][t];
	ent.customSkin = movieFlagSkin[t];
	ent.radius = 80;
	trap->R_AddRefEntityToScene( &ent );
	if ( cg_movieFlagLog.integer ) {	// which clips show a carrier, and how close
		static int lastLog[MAX_CLIENTS];
		if ( cg.time < lastLog[n] || cg.time - lastLog[n] >= 500 ) {
			lastLog[n] = cg.time;
			trap->Print( "movie flag: %d %d %s %.0f%s\n", cg.time, n, blue ? "blue" : "red", Distance( boltOrg, cg.refdef.vieworg ),
				cg.snap && n == cg.snap->ps.clientNum ? " viewed" : "" );
		}
	}
	return qtrue;
}

// cg_movieAnnouncer 0: the announcer channel (CTF flag calls, countdowns, rewards) is dropped while cg_movie is on;
// every other sound plays. The import table is the module's own copy (cg_main.c GetModuleAPI).
static void ( *movieStartLocalSound )( sfxHandle_t sfx, int channelNum );

static void CG_Movie_StartLocalSound( sfxHandle_t sfx, int channelNum ) {
	if ( channelNum == CHAN_ANNOUNCER && cg_movie.integer && !cg_movieAnnouncer.integer ) {
		return;
	}
	movieStartLocalSound( sfx, channelNum );
}

void CG_Movie_HookImports( cgameImport_t *imp ) {
	movieStartLocalSound = imp->S_StartLocalSound;
	imp->S_StartLocalSound = CG_Movie_StartLocalSound;
}
