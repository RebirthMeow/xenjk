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
=========================================================================
Input overlay (UI-097)

A panel at the lower right, above the HUD corner and clear of the weapon
select bar, the spectator text and chat, showing what the player you are
watching presses, and a feed of the actions and binds they use. Hidden for
a free spectator who follows no one. Off by default.

  cg_inputHud 1   movement: W A S D, jump, crouch, walk
  cg_inputHud 2   + attack, alt attack, use, item, and the Force buttons
                  (grip, lightning, drain, "use selected power")
  cg_inputHud 3   + a state line (weapon, saber style, active powers)
                  and the action feed above the panel

Where the inputs come from:

  - Yourself, playing: the real usercmd (trap->GetUserCmd), so every key
    is exact. Keys are drawn filled.
  - The player you follow as a spectator, and anyone in a demo (your own
    demos too: a demo records snapshots, not inputs): inferred from what
    the snapshot shows, as jaPRO and EternalJK do (ps.movementDir and
    speed for W A S D, pm_flags for jump and crouch, EF_FIRING for
    attack, forcePowersActive for the Force buttons, the legs animation
    for walk). A key that did nothing cannot be seen, so inferred keys
    are drawn as outlines and the panel says "inferred". Use, item and
    "use selected power" cannot be inferred and stay dark.

The feed (cg_inputHud 3):

  - Yourself, playing, on an engine with the bind log
    (cl_cgameBindLogApi 1, cl_keys.cpp): each bind that fires, with its
    key, e.g. "F  Force Push", "Q  Saber style", "3  Weapon 3". Binds the
    panel already shows (movement, attack, the held Force buttons, look)
    are left out. cg_inputFeedBinds 0 drops the key, 1 shows it
    (default), 2 shows the whole bind text. Below 2 any chat in a bind
    (say, say_team, tell, messagemode...) is left out, so typed messages
    never show on a stream.
  - Everyone else (and yourself on an engine without the bind log): the
    actions seen in the snapshot: Force powers switching on, push and
    pull, saber style and saber on or off, weapon switches, item use and
    taunts.

  cg_inputHudX, cg_inputHudY    offset from the default place, in 640x480
                                (the overlay's right edge and bottom)
  cg_inputHudScale              size (default 1)
  cg_inputHudAlpha              opacity (default 1)
  cg_inputHudOthers             0: yourself only, 1: also players you
                                follow and demos (default)
  cg_inputFeedTime              how long a feed line stays, ms (1500)
=========================================================================
*/

#include "cg_local.h"
#include "cg_inputhud.h"

#define IH_FEED_LINES		6
#define IH_FEED_FADE		300
#define IH_HOLD_SHOWN		250		// a held bind shows its time once held this long (ms)
#define IH_HOLD_MAX			20000	// a "(held)" line whose release never came (alt-tab, disconnect) lets go after this (ms)

static vmCvar_t cg_inputHud;
static vmCvar_t cg_inputHudX;
static vmCvar_t cg_inputHudY;
static vmCvar_t cg_inputHudScale;
static vmCvar_t cg_inputHudAlpha;
static vmCvar_t cg_inputHudOthers;
static vmCvar_t cg_inputFeedTime;
static vmCvar_t cg_inputFeedBinds;

static const struct {
	vmCvar_t	*vmCvar;
	const char	*name, *value, *description;
} ihCvars[] = {
	{ &cg_inputHud,			"cg_inputHud",			"0",	"input overlay: 0 off, 1 movement keys, 2 + attack, use, item and Force buttons, 3 + weapon and saber line and the action feed. Search words: keys, movementkeys, binds, showkeys" },
	{ &cg_inputHudX,		"cg_inputHudX",			"0",	"input overlay: horizontal offset from its default place, lower right above the HUD corner (640x480 units, + is right)" },
	{ &cg_inputHudY,		"cg_inputHudY",			"0",	"input overlay: vertical offset from its default place, lower right above the HUD corner (640x480 units, + is down)" },
	{ &cg_inputHudScale,	"cg_inputHudScale",		"1",	"input overlay: size" },
	{ &cg_inputHudAlpha,	"cg_inputHudAlpha",		"1",	"input overlay: opacity 0..1" },
	{ &cg_inputHudOthers,	"cg_inputHudOthers",	"1",	"input overlay: 1 also for the player you follow and in demos (inferred from the snapshot), 0 only for yourself" },
	{ &cg_inputFeedTime,	"cg_inputFeedTime",		"1500",	"input overlay: how long an action feed line stays (ms)" },
	{ &cg_inputFeedBinds,	"cg_inputFeedBinds",	"1",	"input overlay feed: 0 actions only, 1 key and action, 2 the whole bind text including chat" },
};

typedef enum {
	IK_JUMP, IK_FWD, IK_CROUCH,
	IK_LEFT, IK_BACK, IK_RIGHT,
	IK_WALK,
	IK_ATTACK, IK_ALT, IK_USE, IK_ITEM,
	IK_GRIP, IK_LIGHTNING, IK_DRAIN, IK_POWER,
	IK_NUM
} ihKey_t;

static const char *ihKeyLabel[IK_NUM] = {
	"JMP", "W", "CRH",
	"A", "S", "D",
	"WLK",
	"ATK", "ALT", "USE", "ITM",
	"GRP", "LTN", "DRN", "FRC",
};

typedef enum {
	IS_OFF,			// not pressed
	IS_EXACT,		// pressed (real input)
	IS_INFERRED,	// looks pressed (from the snapshot)
	IS_UNKNOWN		// cannot be known here
} ihState_t;

typedef struct {
	int		time;			// trap->Milliseconds when added
	int		key;			// the bind's key, -1 for an inferred action
	int		heldMs;			// for a + bind: how long it was held, 0 while held or under IH_HOLD_SHOWN
	qboolean	held;		// a + bind still down
	char	text[96];
} ihLine_t;

static struct {
	qboolean	registered;
	qboolean	bindLogApi;

	// whom the panel last showed; a change resets the tracking below
	int			viewClient;
	int			lastTime;		// cg.time
	qboolean	tracked;

	// last frame's state of the watched player, for the inferred feed
	int			weapon, saberStyle, saberHolstered, handExtend, powersActive;
	float		lastZSpeed;

	// held time of the exact attack buttons (cg.time of the press, 0 = up)
	int			attackSince, altSince;

	int			bindSeen;		// bind log entries already read

	ihLine_t	feed[IH_FEED_LINES];
	int			feedCount;
} ih;

/*
=========================================================================
The feed
=========================================================================
*/

static void IH_FeedAt( int time, int key, qboolean held, const char *text ) {
	ihLine_t *line;

	if ( ih.feedCount == IH_FEED_LINES ) {
		memmove( &ih.feed[0], &ih.feed[1], sizeof( ih.feed[0] ) * ( IH_FEED_LINES - 1 ) );
		ih.feedCount--;
	}
	line = &ih.feed[ih.feedCount++];
	line->time = time;
	line->key = key;
	line->held = held;
	line->heldMs = 0;
	Q_strncpyz( line->text, text, sizeof( line->text ) );
}

static void IH_Feed( int key, qboolean held, const char *text ) {
	IH_FeedAt( trap->Milliseconds(), key, held, text );
}

static const char *ihForceName[NUM_FORCE_POWERS] = {
	"Heal", "Jump", "Speed", "Push", "Pull", "Mind Trick", "Grip", "Lightning", "Rage", "Protect", "Absorb",
	"Team Heal", "Team Energize", "Drain", "Sight", "Saber Offense", "Saber Defense", "Saber Throw",
};

static const char *IH_ForceName( int power ) {
	return power >= 0 && power < NUM_FORCE_POWERS && ihForceName[power] ? ihForceName[power] : "?";
}

static const char *IH_SaberStyleName( int style ) {
	switch ( style ) {
	case SS_FAST:	return "Fast";
	case SS_MEDIUM:	return "Medium";
	case SS_STRONG:	return "Strong";
	case SS_DESANN:	return "Desann";
	case SS_TAVION:	return "Tavion";
	case SS_DUAL:	return "Dual";
	case SS_STAFF:	return "Staff";
	default:		return "?";
	}
}

static const char *IH_WeaponName( int weapon ) {
	switch ( weapon ) {
	case WP_NONE:				return "None";
	case WP_STUN_BATON:			return "Stun Baton";
	case WP_MELEE:				return "Melee";
	case WP_SABER:				return "Saber";
	case WP_BRYAR_PISTOL:		return "Bryar Pistol";
	case WP_BLASTER:			return "E-11 Blaster";
	case WP_DISRUPTOR:			return "Disruptor";
	case WP_BOWCASTER:			return "Bowcaster";
	case WP_REPEATER:			return "Repeater";
	case WP_DEMP2:				return "DEMP 2";
	case WP_FLECHETTE:			return "Flechette";
	case WP_ROCKET_LAUNCHER:	return "Rocket Launcher";
	case WP_THERMAL:			return "Thermal Detonator";
	case WP_TRIP_MINE:			return "Trip Mine";
	case WP_DET_PACK:			return "Det Pack";
	case WP_CONCUSSION:			return "Concussion Rifle";
	case WP_BRYAR_OLD:			return "Bryar Blaster";
	case WP_EMPLACED_GUN:		return "Emplaced Gun";
	case WP_TURRET:				return "Turret";
	default:					return "?";
	}
}

static const char *IH_ItemName( int item ) {
	switch ( item ) {
	case HI_SEEKER:			return "Seeker";
	case HI_SHIELD:			return "Forcefield";
	case HI_MEDPAC:			return "Bacta";
	case HI_MEDPAC_BIG:		return "Big Bacta";
	case HI_BINOCULARS:		return "Binoculars";
	case HI_SENTRY_GUN:		return "Sentry";
	case HI_JETPACK:		return "Jetpack";
	case HI_HEALTHDISP:		return "Health Dispenser";
	case HI_AMMODISP:		return "Ammo Dispenser";
	case HI_EWEB:			return "E-Web";
	case HI_CLOAK:			return "Cloak";
	default:				return "Item";
	}
}

/*
-------------------------------------------------------------------------
Bind text to feed words (yourself, with the bind log)
-------------------------------------------------------------------------
*/

typedef enum { BW_SHOW, BW_PANEL, BW_CHAT } bindWordKind_t;

static const struct {
	const char		*command;	// first word of one command of a bind, compared without case
	bindWordKind_t	kind;
	const char		*label;		// NULL: show the command as typed
} ihBindWords[] = {
	// already on the panel, or not an action
	{ "+forward", BW_PANEL }, { "+back", BW_PANEL }, { "+moveleft", BW_PANEL }, { "+moveright", BW_PANEL },
	{ "+moveup", BW_PANEL }, { "+movedown", BW_PANEL }, { "+speed", BW_PANEL }, { "+attack", BW_PANEL },
	{ "+altattack", BW_PANEL }, { "+use", BW_PANEL }, { "+useforce", BW_PANEL }, { "+force_grip", BW_PANEL },
	{ "+force_lightning", BW_PANEL }, { "+force_drain", BW_PANEL }, { "+button0", BW_PANEL }, { "+button5", BW_PANEL },
	{ "+button6", BW_PANEL }, { "+button7", BW_PANEL }, { "+button9", BW_PANEL }, { "+button10", BW_PANEL },
	{ "+button11", BW_PANEL }, { "+left", BW_PANEL }, { "+right", BW_PANEL }, { "+lookup", BW_PANEL },
	{ "+lookdown", BW_PANEL }, { "+strafe", BW_PANEL }, { "+mlook", BW_PANEL }, { "+scores", BW_PANEL },
	{ "+zoom", BW_PANEL }, { "centerview", BW_PANEL },
	// chat: shown only with cg_inputFeedBinds 2
	{ "say", BW_CHAT }, { "say_team", BW_CHAT }, { "tell", BW_CHAT }, { "messagemode", BW_CHAT },
	{ "messagemode2", BW_CHAT }, { "messagemode3", BW_CHAT }, { "messagemode4", BW_CHAT }, { "vsay", BW_CHAT },
	{ "vsay_team", BW_CHAT }, { "voicechat", BW_CHAT }, { "echo", BW_CHAT }, { "cp", BW_CHAT },
	// actions
	{ "+button2", BW_SHOW, "Use item" }, { "invuse", BW_SHOW, "Use item" },
	{ "force_throw", BW_SHOW, "Force Push" }, { "force_pull", BW_SHOW, "Force Pull" },
	{ "force_speed", BW_SHOW, "Force Speed" }, { "force_heal", BW_SHOW, "Force Heal" },
	{ "force_distract", BW_SHOW, "Mind Trick" }, { "force_rage", BW_SHOW, "Force Rage" },
	{ "force_protect", BW_SHOW, "Force Protect" }, { "force_absorb", BW_SHOW, "Force Absorb" },
	{ "force_healother", BW_SHOW, "Team Heal" }, { "force_forcepowerother", BW_SHOW, "Team Energize" },
	{ "force_seeing", BW_SHOW, "Force Sight" }, { "useGivenForce", BW_SHOW, "Force power" },
	{ "forcenext", BW_SHOW, "Next power" }, { "forceprev", BW_SHOW, "Previous power" },
	{ "saberAttackCycle", BW_SHOW, "Saber style" }, { "sv_saberswitch", BW_SHOW, "Saber on/off" },
	{ "weapnext", BW_SHOW, "Next weapon" }, { "weapprev", BW_SHOW, "Previous weapon" },
	{ "use_seeker", BW_SHOW, "Seeker" }, { "use_field", BW_SHOW, "Forcefield" }, { "use_bacta", BW_SHOW, "Bacta" },
	{ "use_bactabig", BW_SHOW, "Big Bacta" }, { "use_electrobinoculars", BW_SHOW, "Binoculars" },
	{ "zoom", BW_SHOW, "Binoculars" }, { "use_sentry", BW_SHOW, "Sentry" }, { "use_jetpack", BW_SHOW, "Jetpack" },
	{ "use_healthdisp", BW_SHOW, "Health Dispenser" }, { "use_ammodisp", BW_SHOW, "Ammo Dispenser" },
	{ "use_eweb", BW_SHOW, "E-Web" }, { "use_cloak", BW_SHOW, "Cloak" },
	{ "taunt", BW_SHOW, "Taunt" }, { "bow", BW_SHOW, "Bow" }, { "meditate", BW_SHOW, "Meditate" },
	{ "flourish", BW_SHOW, "Flourish" }, { "gloat", BW_SHOW, "Gloat" }, { "engage_duel", BW_SHOW, "Duel challenge" },
	{ "kill", BW_SHOW, "Kill self" },
};

// Appends the feed words for one command of a bind ("weapon 3", "force_throw"); qfalse when it adds nothing
static qboolean IH_BindCommandWords( const char *cmd, char *out, int outSize ) {
	char		word[64];
	const char	*args;
	int			i, len;

	while ( *cmd == ' ' || *cmd == '\t' ) cmd++;
	if ( !*cmd ) {
		return qfalse;
	}
	for ( len = 0; cmd[len] && cmd[len] != ' ' && cmd[len] != '\t' && len < (int)sizeof( word ) - 1; len++ ) {
		word[len] = cmd[len];
	}
	word[len] = '\0';
	args = cmd + len;
	while ( *args == ' ' || *args == '\t' ) args++;

	for ( i = 0; i < (int)ARRAY_LEN( ihBindWords ); i++ ) {
		if ( Q_stricmp( word, ihBindWords[i].command ) ) {
			continue;
		}
		if ( ihBindWords[i].kind == BW_PANEL ) {
			return qfalse;
		}
		if ( ihBindWords[i].kind == BW_CHAT && cg_inputFeedBinds.integer < 2 ) {
			return qfalse;
		}
		if ( ihBindWords[i].label ) {
			Q_strcat( out, outSize, va( "%s%s", out[0] ? ", " : "", ihBindWords[i].label ) );
			return qtrue;
		}
		break;
	}
	if ( !Q_stricmp( word, "weapon" ) && *args ) {
		// "weapon N" counts as in single player (CG_Weapon_f): 1 is the saber (or melee without one; on the saber it
		// switches the blade), 2 and up are N + 2 in the weapon list
		const playerState_t	*ps = &cg.predictedPlayerState;
		int					slot = atoi( args ), weapon;
		const char			*name;

		if ( slot == 1 ) {
			weapon = ( ps->stats[STAT_WEAPONS] & ( 1 << WP_SABER ) ) ? WP_SABER : WP_MELEE;
			name = weapon == WP_SABER && ps->weapon == WP_SABER ? "Saber on/off" : va( "Weapon: %s", IH_WeaponName( weapon ) );
		} else if ( slot > 1 && slot + 2 <= LAST_USEABLE_WEAPON ) {
			weapon = slot + 2;
			name = weapon >= WP_THERMAL && weapon <= WP_DET_PACK ? "Weapon: Explosives" : va( "Weapon: %s", IH_WeaponName( weapon ) );
		} else {
			name = va( "Weapon %s", args );
		}
		Q_strcat( out, outSize, va( "%s%s", out[0] ? ", " : "", name ) );
		return qtrue;
	}
	// anything else: the command as typed, without its arguments (they may be text)
	Q_strcat( out, outSize, va( "%s%s", out[0] ? ", " : "", word ) );
	return qtrue;
}

// The feed line for a whole bind; qfalse when the bind has nothing to show. *holds: a command the line shows is a
// +command, so the line waits for the key's release (a +attack the panel shows does not make "force_throw" held)
static qboolean IH_BindLine( const char *binding, char *out, int outSize, qboolean *holds ) {
	char		buf[128], *p, *end;
	qboolean	any = qfalse, full = (qboolean)( cg_inputFeedBinds.integer >= 2 );

	out[0] = '\0';
	*holds = qfalse;
	if ( full ) {
		Q_strncpyz( out, binding, outSize );
	}
	Q_strncpyz( buf, binding, sizeof( buf ) );
	for ( p = buf; p; p = end ) {
		end = strchr( p, ';' );
		if ( end ) {
			*end++ = '\0';
		}
		while ( *p == ' ' || *p == '\t' ) p++;
		if ( full ? *p != '\0' : IH_BindCommandWords( p, out, outSize ) ) {
			any = qtrue;
			if ( *p == '+' ) {
				*holds = qtrue;
			}
		}
	}
	return any;
}

static void IH_ReadBindLog( qboolean show ) {
	keyBindEvent_t	ev;
	int				count, i, j;
	char			text[96];
	qboolean		holds;

	count = trap->ext.Key_GetBindEvent( -1, NULL );
	if ( ih.bindSeen > count || ih.bindSeen < count - KEYBINDLOG_SIZE ) {
		ih.bindSeen = count - KEYBINDLOG_SIZE > 0 ? count - KEYBINDLOG_SIZE : 0;
	}
	for ( i = ih.bindSeen; i < count; i++ ) {
		trap->ext.Key_GetBindEvent( i, &ev );
		if ( ev.key < 0 || !show ) {
			continue;
		}
		if ( !ev.down ) {	// the release of a + bind: the line that key started gets its held time
			for ( j = ih.feedCount - 1; j >= 0; j-- ) {
				if ( ih.feed[j].key == ev.key && ih.feed[j].held ) {
					int heldMs = ev.time - ih.feed[j].time;
					ih.feed[j].held = qfalse;
					ih.feed[j].heldMs = heldMs >= IH_HOLD_SHOWN ? heldMs : 0;
					ih.feed[j].time = ev.time;	// stays on screen from the release
					break;
				}
			}
			continue;
		}
		if ( !IH_BindLine( ev.binding, text, sizeof( text ), &holds ) ) {
			continue;
		}
		IH_FeedAt( ev.time, ev.key, holds,
			cg_inputFeedBinds.integer >= 1 ? va( "^3%s^7  %s", ev.keyName, text ) : text );
	}
	ih.bindSeen = count;
}

/*
-------------------------------------------------------------------------
Inferred actions (anyone, from the snapshot)
-------------------------------------------------------------------------
*/

static qboolean IH_FeedInferred( void );

static void IH_TrackState( const playerState_t *ps, qboolean feed ) {
	const int	shownPowers = ( 1 << FP_HEAL ) | ( 1 << FP_SPEED ) | ( 1 << FP_TELEPATHY ) | ( 1 << FP_RAGE ) |
		( 1 << FP_PROTECT ) | ( 1 << FP_ABSORB ) | ( 1 << FP_TEAM_HEAL ) | ( 1 << FP_TEAM_FORCE ) | ( 1 << FP_SEE );
	int			rising, power;

	if ( feed && ih.tracked ) {
		if ( ps->weapon != ih.weapon ) {
			IH_Feed( -1, qfalse, va( "Weapon: %s", IH_WeaponName( ps->weapon ) ) );
		} else if ( ps->weapon == WP_SABER ) {
			if ( ps->fd.saberAnimLevel != ih.saberStyle ) {
				IH_Feed( -1, qfalse, va( "Saber style: %s", IH_SaberStyleName( ps->fd.saberAnimLevel ) ) );
			}
			if ( !ps->saberHolstered != !ih.saberHolstered ) {
				IH_Feed( -1, qfalse, ps->saberHolstered ? "Saber off" : "Saber on" );
			}
		}
		if ( ps->forceHandExtend != ih.handExtend ) {
			if ( ps->forceHandExtend == HANDEXTEND_FORCEPUSH ) {
				IH_Feed( -1, qfalse, "Force Push" );
			} else if ( ps->forceHandExtend == HANDEXTEND_FORCEPULL ) {
				IH_Feed( -1, qfalse, "Force Pull" );
			}
		}
		rising = ps->fd.forcePowersActive & ~ih.powersActive & shownPowers;
		for ( power = 0; rising && power < NUM_FORCE_POWERS; power++ ) {
			if ( rising & ( 1 << power ) ) {
				IH_Feed( -1, qfalse, va( "Force %s", IH_ForceName( power ) ) );
				rising &= ~( 1 << power );
			}
		}
	}
	ih.weapon = ps->weapon;
	ih.saberStyle = ps->fd.saberAnimLevel;
	ih.saberHolstered = ps->saberHolstered;
	ih.handExtend = ps->forceHandExtend;
	ih.powersActive = ps->fd.forcePowersActive;
	ih.tracked = qtrue;
}

void CG_InputHud_OnEntityEvent( const centity_t *cent, int event ) {
	if ( !ih.registered || cg_inputHud.integer < 3 || !cg.snap || !IH_FeedInferred() ) {
		return;
	}
	if ( cent->currentState.number != cg.predictedPlayerState.clientNum ) {
		return;
	}
	if ( event >= EV_USE_ITEM0 && event <= EV_USE_ITEM15 ) {
		IH_Feed( -1, qfalse, va( "Use: %s", IH_ItemName( event - EV_USE_ITEM0 ) ) );
	} else if ( event == EV_TAUNT ) {
		IH_Feed( -1, qfalse, "Taunt" );
	}
}

/*
=========================================================================
The panel
=========================================================================
*/

// Yourself, playing (not following, not a demo): the inputs are real
static qboolean IH_Live( void ) {
	const playerState_t *ps = &cg.predictedPlayerState;
	return (qboolean)( !cg.demoPlayback && ps->clientNum == cg.clientNum && !( ps->pm_flags & PMF_FOLLOW ) );
}

// The feed comes from the snapshot rather than the bind log
static qboolean IH_FeedInferred( void ) {
	return (qboolean)( !IH_Live() || !ih.bindLogApi );
}

static qboolean IH_IsWalkAnim( int anim ) {
	switch ( anim ) {
	case BOTH_WALK1: case BOTH_WALK2: case BOTH_WALK_STAFF: case BOTH_WALKBACK_STAFF:
	case BOTH_WALK_DUAL: case BOTH_WALKBACK_DUAL: case BOTH_WALKBACK1: case BOTH_WALKBACK2:
		return qtrue;
	default:
		return qfalse;
	}
}

static void IH_Exact( ihState_t *keys ) {
	usercmd_t	cmd;
	int			i;

	memset( &cmd, 0, sizeof( cmd ) );
	trap->GetUserCmd( trap->GetCurrentCmdNumber(), &cmd );
	for ( i = 0; i < IK_NUM; i++ ) {
		keys[i] = IS_OFF;
	}
	#define IH_SET( k, on ) keys[k] = ( on ) ? IS_EXACT : IS_OFF
	IH_SET( IK_FWD, cmd.forwardmove > 0 );
	IH_SET( IK_BACK, cmd.forwardmove < 0 );
	IH_SET( IK_RIGHT, cmd.rightmove > 0 );
	IH_SET( IK_LEFT, cmd.rightmove < 0 );
	IH_SET( IK_JUMP, cmd.upmove > 0 );
	IH_SET( IK_CROUCH, cmd.upmove < 0 );
	IH_SET( IK_WALK, cmd.buttons & BUTTON_WALKING );
	IH_SET( IK_ATTACK, cmd.buttons & BUTTON_ATTACK );
	IH_SET( IK_ALT, cmd.buttons & BUTTON_ALT_ATTACK );
	IH_SET( IK_USE, cmd.buttons & BUTTON_USE );
	IH_SET( IK_ITEM, cmd.buttons & BUTTON_USE_HOLDABLE );
	IH_SET( IK_GRIP, cmd.buttons & BUTTON_FORCEGRIP );
	IH_SET( IK_LIGHTNING, cmd.buttons & BUTTON_FORCE_LIGHTNING );
	IH_SET( IK_DRAIN, cmd.buttons & BUTTON_FORCE_DRAIN );
	IH_SET( IK_POWER, cmd.buttons & BUTTON_FORCEPOWER );
	#undef IH_SET
}

static void IH_Inferred( ihState_t *keys ) {
	const playerState_t	*ps = &cg.predictedPlayerState;
	const float			xySpeed = sqrtf( ps->velocity[0] * ps->velocity[0] + ps->velocity[1] * ps->velocity[1] );
	const float			zSpeed = ps->velocity[2];
	int					i, dir = ps->movementDir;

	for ( i = 0; i < IK_NUM; i++ ) {
		keys[i] = IS_OFF;
	}
	keys[IK_USE] = keys[IK_ITEM] = keys[IK_POWER] = IS_UNKNOWN;

	#define IH_SET( k, on ) keys[k] = ( on ) ? IS_INFERRED : IS_OFF
	if ( xySpeed >= 9.0f ) {	// movementDir 0..7 = W, WA, A, AS, S, SD, D, DW (bg_pmove.c PM_SetMovementDir)
		IH_SET( IK_FWD, dir == 0 || dir == 1 || dir == 7 );
		IH_SET( IK_LEFT, dir == 1 || dir == 2 || dir == 3 );
		IH_SET( IK_BACK, dir == 3 || dir == 4 || dir == 5 );
		IH_SET( IK_RIGHT, dir == 5 || dir == 6 || dir == 7 );
	}
	IH_SET( IK_JUMP, ( ps->pm_flags & PMF_JUMP_HELD ) ||
		( ps->groundEntityNum == ENTITYNUM_NONE && zSpeed > 8.0f && zSpeed > ih.lastZSpeed && !ps->fd.forceGripCripple ) );
	IH_SET( IK_CROUCH, ( ps->pm_flags & PMF_DUCKED ) || BG_InRoll( (playerState_t *)ps, ps->legsAnim ) );
	IH_SET( IK_WALK, IH_IsWalkAnim( ps->legsAnim ) );
	IH_SET( IK_ATTACK, ( ( ps->eFlags & EF_FIRING ) && !( ps->eFlags & EF_ALT_FIRING ) ) ||
		( ps->weapon == WP_SABER && BG_SaberInAttack( ps->saberMove ) ) );
	IH_SET( IK_ALT, ps->eFlags & EF_ALT_FIRING );
	IH_SET( IK_GRIP, ps->fd.forcePowersActive & ( 1 << FP_GRIP ) );
	IH_SET( IK_LIGHTNING, ps->fd.forcePowersActive & ( 1 << FP_LIGHTNING ) );
	IH_SET( IK_DRAIN, ps->fd.forcePowersActive & ( 1 << FP_DRAIN ) );
	#undef IH_SET
	ih.lastZSpeed = zSpeed;
}

static void IH_Color( vec4_t out, float r, float g, float b, float a ) {
	float alpha = cg_inputHudAlpha.value;
	if ( alpha < 0.0f ) alpha = 0.0f;
	if ( alpha > 1.0f ) alpha = 1.0f;
	VectorSet4( out, r, g, b, a * alpha );
}

static void IH_DrawKey( float x, float y, float w, float h, float charW, float charH, ihKey_t key, ihState_t state,
	float hold ) {
	vec4_t		fill, edge, text;
	const char	*label = ihKeyLabel[key];
	float		tw;

	switch ( state ) {
	case IS_EXACT:
		IH_Color( fill, 0.95f, 0.95f, 0.95f, 0.85f );
		IH_Color( edge, 1.0f, 1.0f, 1.0f, 0.95f );
		IH_Color( text, 0.05f, 0.05f, 0.05f, 1.0f );
		break;
	case IS_INFERRED:
		IH_Color( fill, 0.45f, 0.75f, 1.0f, 0.30f );
		IH_Color( edge, 0.55f, 0.85f, 1.0f, 0.95f );
		IH_Color( text, 0.85f, 0.95f, 1.0f, 1.0f );
		break;
	case IS_UNKNOWN:
		IH_Color( fill, 0.0f, 0.0f, 0.0f, 0.15f );
		IH_Color( edge, 1.0f, 1.0f, 1.0f, 0.08f );
		IH_Color( text, 1.0f, 1.0f, 1.0f, 0.20f );
		break;
	default:
		IH_Color( fill, 0.0f, 0.0f, 0.0f, 0.35f );
		IH_Color( edge, 1.0f, 1.0f, 1.0f, 0.25f );
		IH_Color( text, 1.0f, 1.0f, 1.0f, 0.55f );
		break;
	}
	CG_FillRect( x, y, w, h, fill );
	CG_DrawRect( x, y, w, h, 0.5f, edge );
	if ( hold > 0.0f ) {	// held time of an exact attack button, a bar along the bottom (full at 2 s)
		vec4_t bar;
		IH_Color( bar, 1.0f, 0.65f, 0.1f, 0.95f );
		CG_FillRect( x + 1, y + h - 2, ( w - 2 ) * ( hold > 1.0f ? 1.0f : hold ), 1.5f, bar );
	}
	tw = CG_HudStringWidth( label, (int)charW );
	CG_DrawStringExt( (int)( x + ( w - tw ) * 0.5f + 0.5f ), (int)( y + ( h - charH ) * 0.5f + 0.5f ), label, text,
		qtrue, qfalse, (int)charW, (int)charH, 0 );
}

// One line of text right-aligned at right, on a faint dark backing and without the charset drop shadow (its fixed
// 2-unit offset is as big as these glyphs and doubles every letter)
static void IH_DrawTextLine( float right, float y, const char *text, float charW, float charH, float alpha ) {
	const float	padX = CG_HudCharWidth( 2.0f ), padY = 1.5f;
	const float	tw = (float)CG_HudStringWidth( text, (int)charW );
	vec4_t		back, c;

	if ( !text[0] || alpha <= 0.0f ) {
		return;
	}
	IH_Color( back, 0.0f, 0.0f, 0.0f, 0.45f * alpha );
	IH_Color( c, 1.0f, 1.0f, 1.0f, 0.95f * alpha );
	CG_FillRect( right - tw - 2 * padX, y - padY, tw + 2 * padX, charH + 2 * padY, back );
	CG_DrawStringExt( (int)( right - padX - tw + 0.5f ), (int)( y + 0.5f ), text, c, qfalse, qfalse, (int)charW, (int)charH, 0 );
}

static void IH_StateLine( char *out, int outSize ) {
	const playerState_t	*ps = &cg.predictedPlayerState;
	int					power;
	qboolean			first = qtrue;

	if ( ps->weapon == WP_SABER ) {
		Com_sprintf( out, outSize, "Saber %s%s", IH_SaberStyleName( ps->fd.saberAnimLevel ), ps->saberHolstered ? " (off)" : "" );
	} else {
		Q_strncpyz( out, IH_WeaponName( ps->weapon ), outSize );
	}
	for ( power = 0; power < NUM_FORCE_POWERS; power++ ) {
		if ( power == FP_LEVITATION || !( ps->fd.forcePowersActive & ( 1 << power ) ) ) {
			continue;
		}
		Q_strcat( out, outSize, va( "%s%s", first ? "   ^5" : ", ", IH_ForceName( power ) ) );
		first = qfalse;
	}
}

void CG_InputHud_Draw( void ) {
	const playerState_t	*ps;
	ihState_t			keys[IK_NUM];
	qboolean			live, exact;
	float				scale, aspect, kw, kh, gap, charW, charH, labelW, labelH, lineH;
	float				leftW, rightW, blockGap, panelW, panelH, right, x0, y0;
	int					level, i, now;
	char				line[128];

	if ( !ih.registered ) {
		char api[16];
		for ( i = 0; i < (int)ARRAY_LEN( ihCvars ); i++ ) {
			trap->Cvar_Register( ihCvars[i].vmCvar, ihCvars[i].name, ihCvars[i].value, CVAR_ARCHIVE );
		}
		trap->Cvar_VariableStringBuffer( "com_cvarDescImport", api, sizeof( api ) );
		if ( atoi( api ) == 1 && trap->ext.Cvar_SetDescription ) {
			for ( i = 0; i < (int)ARRAY_LEN( ihCvars ); i++ ) {
				trap->ext.Cvar_SetDescription( ihCvars[i].name, ihCvars[i].description );
			}
		}
		trap->Cvar_VariableStringBuffer( "cl_cgameBindLogApi", api, sizeof( api ) );	// the import table is that long
		ih.bindLogApi = (qboolean)( atoi( api ) >= 1 && trap->ext.Key_GetBindEvent );
		ih.registered = qtrue;
	}
	for ( i = 0; i < (int)ARRAY_LEN( ihCvars ); i++ ) {
		trap->Cvar_Update( ihCvars[i].vmCvar );
	}

	level = cg_inputHud.integer;
	live = IH_Live();
	ps = &cg.predictedPlayerState;
	// a free spectator (not following anyone) has no keys worth showing, and the panel would sit on the spectator text
	if ( level <= 0 || !cg.snap || ps->pm_type == PM_INTERMISSION || ( !live && !cg_inputHudOthers.integer ) ||
		( !( ps->pm_flags & PMF_FOLLOW ) &&
			( ps->pm_type == PM_SPECTATOR || ps->persistant[PERS_TEAM] == TEAM_SPECTATOR ) ) ) {
		ih.tracked = qfalse;
		ih.feedCount = 0;
		if ( ih.bindLogApi ) {
			ih.bindSeen = trap->ext.Key_GetBindEvent( -1, NULL );	// binds pressed while hidden are not shown later
		}
		return;
	}

	// a different player, or time went back (a demo seek, a map restart): start over
	if ( ps->clientNum != ih.viewClient || cg.time < ih.lastTime ) {
		ih.viewClient = ps->clientNum;
		ih.tracked = qfalse;
		ih.feedCount = 0;
		ih.attackSince = ih.altSince = 0;
		ih.lastZSpeed = 0.0f;
	}
	ih.lastTime = cg.time;

	exact = live;
	if ( exact ) {
		IH_Exact( keys );
	} else {
		IH_Inferred( keys );
	}

	// the feed
	if ( ih.bindLogApi ) {
		IH_ReadBindLog( (qboolean)( level >= 3 && live ) );
	}
	IH_TrackState( ps, (qboolean)( level >= 3 && IH_FeedInferred() ) );

	// held time of the real attack buttons
	ih.attackSince = keys[IK_ATTACK] == IS_EXACT ? ( ih.attackSince ? ih.attackSince : cg.time ) : 0;
	ih.altSince = keys[IK_ALT] == IS_EXACT ? ( ih.altSince ? ih.altSince : cg.time ) : 0;

	// Layout, in 640x480; widths keep their shape on wide screens like the HUD text (cg_hudCharAspect).
	//
	// The default place is the lower right, between the screen's middle and its right edge, above the HUD corners.
	// The bottom centre holds the weapon, item and Force select bar and its name ("Lightsaber", y 400-470), the
	// spectator lines ("SPECTATOR", "Choose Join", y 420-460) and the duel icons; the bottom corners hold health,
	// armour, Force and ammo (y 400 and below); chat is on the left (x 30, ending at cg_chatBoxHeight 350; only a
	// message over about 60 characters reaches x 425); the pickup icon, the lagometer, the net line and the
	// power-duel icon sit at x 566 and beyond; the upper right stack (fps, timer, radar, scores, powerups) is above.
	// So the whole overlay (feed, panel, state line) is right-aligned at x IH_RIGHT and ends at y IH_BOTTOM: x about
	// 425-560, y about 245-392 at 4:3, narrower at 16:9. cg_inputHudX/Y move it from there.
	#define IH_RIGHT	560.0f
	#define IH_BOTTOM	392.0f
	scale = cg_inputHudScale.value > 0.1f ? cg_inputHudScale.value : 0.1f;
	aspect = CG_HudCharWidth( 1.0f );
	kh = 14.0f * scale;
	kw = 24.0f * scale * aspect;		// a three-letter label at labelW is 15 wide: 4.5 clear on each side
	gap = 2.0f * scale;
	labelW = 5.0f * scale;
	labelH = 7.0f * scale;
	charW = 6.0f * scale;
	charH = 8.0f * scale;
	lineH = charH + 5.0f * scale;		// text lines: the glyphs, their backing and a little air
	leftW = 3 * kw + 2 * gap * aspect;
	rightW = 2 * kw + gap * aspect;
	blockGap = 8.0f * scale * aspect;
	panelW = level >= 2 ? leftW + blockGap + rightW : leftW;
	panelH = 3 * kh + 2 * gap + ( level >= 2 ? gap + kh : 0 );
	right = IH_RIGHT + cg_inputHudX.value;
	x0 = right - panelW;
	y0 = IH_BOTTOM + cg_inputHudY.value - panelH - ( level >= 3 ? gap * 2 + lineH : 0.0f );

	// movement block
	#define IH_KEY( col, row, k, hold ) IH_DrawKey( x0 + ( col ) * ( kw + gap * aspect ), y0 + ( row ) * ( kh + gap ), \
		kw, kh, labelW, labelH, k, keys[k], hold )
	IH_KEY( 0, 0, IK_JUMP, 0.0f );
	IH_KEY( 1, 0, IK_FWD, 0.0f );
	IH_KEY( 2, 0, IK_CROUCH, 0.0f );
	IH_KEY( 0, 1, IK_LEFT, 0.0f );
	IH_KEY( 1, 1, IK_BACK, 0.0f );
	IH_KEY( 2, 1, IK_RIGHT, 0.0f );
	IH_KEY( 0, 2, IK_WALK, 0.0f );
	#undef IH_KEY
	if ( !exact ) {	// say what the outlines mean, in the free cells beside WLK
		vec4_t c;
		IH_Color( c, 0.55f, 0.85f, 1.0f, 0.9f );
		CG_DrawStringExt( (int)( x0 + kw + gap * aspect + CG_HudCharWidth( 3.0f ) ), (int)( y0 + 2 * ( kh + gap ) + ( kh - labelH ) * 0.5f + 0.5f ),
			"inferred", c, qtrue, qfalse, (int)labelW, (int)labelH, 0 );
	}

	if ( level >= 2 ) {
		const float	rx = x0 + leftW + blockGap;
		const float	fw = ( panelW - 3 * gap * aspect ) / 4.0f;
		float		fy = y0 + 3 * ( kh + gap );
		float		holdA = ih.attackSince ? ( cg.time - ih.attackSince ) / 2000.0f : 0.0f;
		float		holdB = ih.altSince ? ( cg.time - ih.altSince ) / 2000.0f : 0.0f;

		IH_DrawKey( rx, y0, kw, kh, labelW, labelH, IK_ATTACK, keys[IK_ATTACK], holdA );
		IH_DrawKey( rx + kw + gap * aspect, y0, kw, kh, labelW, labelH, IK_ALT, keys[IK_ALT], holdB );
		IH_DrawKey( rx, y0 + kh + gap, kw, kh, labelW, labelH, IK_USE, keys[IK_USE], 0.0f );
		IH_DrawKey( rx + kw + gap * aspect, y0 + kh + gap, kw, kh, labelW, labelH, IK_ITEM, keys[IK_ITEM], 0.0f );
		for ( i = 0; i < 4; i++ ) {
			IH_DrawKey( x0 + i * ( fw + gap * aspect ), fy, fw, kh, labelW, labelH, (ihKey_t)( IK_GRIP + i ),
				keys[IK_GRIP + i], 0.0f );
		}
	}

	if ( level < 3 ) {
		return;
	}

	// state line under the panel
	IH_StateLine( line, sizeof( line ) );
	IH_DrawTextLine( right, y0 + panelH + gap * 2 + ( lineH - charH ) * 0.5f, line, charW, charH, 1.0f );

	// the feed above the panel, newest at the bottom
	now = trap->Milliseconds();
	{
		const int	life = cg_inputFeedTime.integer > 0 ? cg_inputFeedTime.integer : 1500;
		int			shown = 0;

		// drop lines that have run out (a held bind stays while held)
		for ( i = 0; i < ih.feedCount; ) {
			if ( ih.feed[i].held && now - ih.feed[i].time > IH_HOLD_MAX ) {	// its release never came: fade it out now
				ih.feed[i].held = qfalse;
				ih.feed[i].time = now - ( life - IH_FEED_FADE );
			}
			if ( !ih.feed[i].held && now - ih.feed[i].time > life ) {
				memmove( &ih.feed[i], &ih.feed[i + 1], sizeof( ih.feed[0] ) * ( ih.feedCount - i - 1 ) );
				ih.feedCount--;
				continue;
			}
			i++;
		}
		for ( i = ih.feedCount - 1; i >= 0; i--, shown++ ) {
			const ihLine_t	*fl = &ih.feed[i];
			int				age = now - fl->time;
			float			a = fl->held || age < life - IH_FEED_FADE ? 1.0f : (float)( life - age ) / IH_FEED_FADE;

			if ( fl->heldMs ) {
				Com_sprintf( line, sizeof( line ), "%s ^7(held %.1f s)", fl->text, fl->heldMs / 1000.0f );
			} else if ( fl->held ) {
				Com_sprintf( line, sizeof( line ), "%s ^7(held)", fl->text );
			} else {
				Q_strncpyz( line, fl->text, sizeof( line ) );
			}
			IH_DrawTextLine( right, y0 - gap - ( shown + 1 ) * lineH + ( lineH - charH ) * 0.5f, line, charW, charH,
				a < 0.0f ? 0.0f : a );
		}
	}
	#undef IH_RIGHT
	#undef IH_BOTTOM
}
