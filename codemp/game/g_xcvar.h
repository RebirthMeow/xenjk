/*
===========================================================================
Copyright (C) 1999 - 2005, Id Software, Inc.
Copyright (C) 2000 - 2013, Raven Software, Inc.
Copyright (C) 2001 - 2013, Activision, Inc.
Copyright (C) 2013 - 2015, OpenJK contributors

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

#include "qcommon/q_version.h"

#if defined(XCVAR_PROTO)
	#define XCVAR_DEF( name, defVal, update, flags, announce ) extern vmCvar_t name;
#elif defined(XCVAR_DECL)
	#define XCVAR_DEF( name, defVal, update, flags, announce ) vmCvar_t name;
#elif defined(XCVAR_LIST)
	#define XCVAR_DEF( name, defVal, update, flags, announce ) { & name , #name , defVal , update , flags , announce },
#else
	#warning "missing XCVAR expansion def"
	#define XCVAR_DEF( ... )
#endif

XCVAR_DEF( bg_fighterAltControl,		"0",			NULL,						CVAR_SYSTEMINFO,								qtrue )
XCVAR_DEF( capturelimit,				"8",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_NORESTART,	qtrue )
XCVAR_DEF( com_optvehtrace,				"0",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( d_altRoutes,					"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_asynchronousGroupAI,		"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_break,						"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_JediAI,					"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_noGroupAI,					"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_noroam,					"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_npcai,						"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_npcaiming,					"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_npcfreeze,					"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_noIntermissionWait,		"0",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( d_patched,					"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_perPlayerGhoul2,			"0",			NULL,						CVAR_CHEAT,										qtrue )
XCVAR_DEF( d_powerDuelPrint,			"0",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( d_projectileGhoul2Collision,	"1",			NULL,						CVAR_CHEAT,										qtrue )
XCVAR_DEF( d_saberAlwaysBoxTrace,		"0",			NULL,						CVAR_CHEAT,										qtrue )
XCVAR_DEF( d_saberBoxTraceSize,			"0",			NULL,						CVAR_CHEAT,										qtrue )
XCVAR_DEF( d_saberCombat,				"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( d_saberGhoul2Collision,		"1",			NULL,						CVAR_CHEAT,										qtrue )
XCVAR_DEF( d_saberInterpolate,			"0",			NULL,						CVAR_CHEAT,										qtrue )
XCVAR_DEF( d_saberKickTweak,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( d_saberSPStyleDamage,		"1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( d_saberStanceDebug,			"0",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( d_siegeSeekerNPC,			"0",			NULL,						CVAR_CHEAT,										qtrue )
XCVAR_DEF( dedicated,					"0",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( developer,					"0",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( dmflags,						"0",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE,					qtrue )
XCVAR_DEF( duel_fraglimit,				"10",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_NORESTART,	qtrue )
XCVAR_DEF( fraglimit,					"20",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_NORESTART,	qtrue )
XCVAR_DEF( g_adaptRespawn,				"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_allowDuelSuicide,			"1",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_allowHighPingDuelist,		"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_allowNPC,					"1",			NULL,						CVAR_CHEAT,										qtrue )
XCVAR_DEF( g_allowTeamVote,				"1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_allowVote,					"-1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_antiFakePlayer,			"1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_armBreakage,				"0",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_austrian,					"0",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_autoMapCycle,				"0",			NULL,						CVAR_ARCHIVE|CVAR_NORESTART,					qtrue )
XCVAR_DEF( g_banIPs,					"",				NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_charRestrictRGB,			"1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_duelWeaponDisable,			"1",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_LATCH,		qtrue )
XCVAR_DEF( g_debugAlloc,				"0",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_debugDamage,				"0",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_debugMelee,				"0",			NULL,						CVAR_SERVERINFO,								qtrue )
XCVAR_DEF( g_debugMove,					"0",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_debugSaberLocks,			"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( g_debugServerSkel,			"0",			NULL,						CVAR_CHEAT,										qfalse )
#ifdef _DEBUG
XCVAR_DEF( g_disableServerG2,			"0",			NULL,						CVAR_NONE,										qtrue )
#endif
XCVAR_DEF( g_dismember,					"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_goreGrip,						"1",			NULL,						CVAR_ARCHIVE,									qtrue )	// xenjk: with g_gore, a Force grip kill takes the head: 1 pops it off at the neck, 2 bursts it (blood and meat, cg_gore.c)
XCVAR_DEF( g_gore,							"1",			NULL,						CVAR_ARCHIVE,									qtrue )	// xenjk: 1 saber kills cut where the blade hit, explosive kills tear limbs off, disruptor headshots take the head (deaths only; g_dismember keeps its chance meaning when 0)
XCVAR_DEF( g_doWarmup,					"0",			NULL,						CVAR_NONE,										qtrue )
//XCVAR_DEF( g_engineModifications,		"1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_ff_objectives,				"0",			NULL,						CVAR_CHEAT|CVAR_NORESTART,						qtrue )
XCVAR_DEF( g_filterBan,					"1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_fixSaberDisarmBonus,		"1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_fixSaberMoveData,			"1",			CVU_FixSaberMoveData,		CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_fixRunWalkAnims,			"1",			CVU_FixRunWalkAnims,		CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_fixWeaponAttackAnim,		"1",			CVU_FixWeaponAttackAnim,	CVAR_ARCHIVE,									qfalse )
// g_fixGolanDamage (base_enhanced): a flechette alt ball's direct hit exploded twice in stock code, so everyone
// near it but the victim took its splash twice. 0 stock; 1 one hit on players, plus a knockback-only blast when
// the ball hits something that is not a client (corpse, breakable: golan jumps keep their push); 2 that blast on
// every direct hit; 3 no extra blast.
XCVAR_DEF( g_fixGolanDamage,			"1",			NULL,						CVAR_ARCHIVE,									qtrue )
// base_enhanced: Force ports (be_force.c; docs/ports/base_enhanced.json). Upstream's cvar names. The defaults are
// the competitive profile (on by default; tools/fixtures/competitive/base_enhanced_profile.cfg
// states them); stock OpenJK is tools/fixtures/competitive/stock_force_profile.cfg. The g_be* switches cover changes
// upstream made unconditionally. The two reworks are latched (next map); none is archived, so a run never persists
// into a homepath config that a fixture later loads.
XCVAR_DEF( g_beGripCooldowns,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_beGripDistance,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_bePushKnockedDown,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_beTeamEnergizeLiving,		"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_drainRework,				"2",			NULL,						CVAR_LATCH,									qtrue )
XCVAR_DEF( g_sendForceTimers,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixForceTimers,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_gripAbsorbFix,				"0",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_gripRefreshRate,			"300",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_gripRework,				"2",			NULL,						CVAR_LATCH,									qtrue )
XCVAR_DEF( g_protect3DamageReduction,	"0.70",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_redirectWrongThTeBinds,	"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_thTeRequiresLOS,			"0",			NULL,						CVAR_NONE,										qtrue )
// Tick independence (g_tick.c): one switch per area, 0 restores the stock frame-tied code.
// Not archived, like the base_enhanced switches above.
XCVAR_DEF( g_tickSabers,				"1",			NULL,						CVAR_NONE,										qtrue )	// xenjk tick independence (g_tick.c): saber timers and amounts the same at any sv_fps; 0 = the stock frame-tied code
XCVAR_DEF( g_tickForce,					"1",			NULL,						CVAR_NONE,										qtrue )	// xenjk tick independence (g_tick.c): Force power timers, drains and upkeep the same at any sv_fps; 0 = the stock frame-tied code
XCVAR_DEF( g_tickWeapons,				"1",			NULL,						CVAR_NONE,										qtrue )	// xenjk tick independence (g_tick.c): weapon and missile timers the same at any sv_fps; 0 = the stock frame-tied code
XCVAR_DEF( g_tickItems,					"1",			NULL,						CVAR_NONE,										qtrue )	// xenjk tick independence (g_tick.c): use key, stations, items and client timers the same at any sv_fps; 0 = the stock frame-tied code
XCVAR_DEF( g_tickSiege,					"1",			NULL,						CVAR_NONE,										qtrue )	// xenjk tick independence (g_tick.c): siege healing, supply and turrets the same at any sv_fps; 0 = the stock frame-tied code
XCVAR_DEF( g_tickMaps,					"1",			NULL,						CVAR_NONE,										qtrue )	// xenjk tick independence (g_tick.c): movers, triggers, map entities and ICARUS the same at any sv_fps; 0 = the stock frame-tied code
XCVAR_DEF( g_tickNPCs,					"1",			NULL,						CVAR_NONE,										qtrue )	// xenjk tick independence (g_tick.c): NPC thinks the same at any sv_fps; 0 = the stock frame-tied code
XCVAR_DEF( g_droppedFlagSpawnProtectionRadius,			"1024",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_droppedFlagSpawnProtectionDuration,			"10000",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixWeaponChargeTime,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_improvedHoming,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_improvedHomingThreshold,			"500",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixCorpseSniping,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixFreshWeaponAmmo,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixDisarmFiring,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_beThermalDirectDamage,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_beSaberOneshotsExplosives,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_beHeadFriction,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_beRoll100,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixRoll,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixWallgrab,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixForceJumpAnimationLock,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_beDfaJumpCheck,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixDempSaberThrow,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fixNoAmmoShootAnimation,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fix5AmmoSniping,			"1",			NULL,						CVAR_NONE,										qtrue )
// base_enhanced: CTF stats (be_stats.c): /stats /ctfstats /stat and rcon stats; passive, 0 tracks and prints nothing.
// g_autoStats prints the tables at intermission, g_statsCaptureTimes the capture timeline (upstream names).
XCVAR_DEF( g_beStats,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_autoStats,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_statsCaptureTimes,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_forceBasedTeams,			"0",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_LATCH,		qfalse )
XCVAR_DEF( g_forceClientUpdateRate,		"250",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_forceDodge,				"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_forcePowerDisable,			"0",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_LATCH,		qtrue )
XCVAR_DEF( g_forceRegenTime,			"200",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_forceRespawn,				"60",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_fraglimitVoteCorrection,	"1",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_friendlyFire,				"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_friendlySaber,				"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_bikeDebug,				"0",			NULL,						CVAR_NONE,										qfalse )	// ms between bike state prints (bg_bikemove.c); 0 off
XCVAR_DEF( g_g2TraceLod,				"3",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_gametype,					"0",			NULL,						CVAR_SERVERINFO|CVAR_LATCH,						qfalse )
XCVAR_DEF( g_gravity,					"800",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_inactivity,				"0",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_jediVmerc,					"0",			NULL,						CVAR_SERVERINFO|CVAR_LATCH|CVAR_ARCHIVE,		qtrue )
XCVAR_DEF( g_knockback,					"1000",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_locationBasedDamage,		"2",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_log,						"games.log",	NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_logClientInfo,				"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_logSync,					"0",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_maxConnPerIP,				"3",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_maxForceRank,				"7",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_LATCH,		qfalse )
XCVAR_DEF( g_maxGameClients,			"0",			NULL,						CVAR_SERVERINFO|CVAR_LATCH|CVAR_ARCHIVE,		qfalse )
XCVAR_DEF( g_maxHolocronCarry,			"3",			NULL,						CVAR_LATCH,										qfalse )
XCVAR_DEF( g_motd,						"",				NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_moveStyleDebug,			"0",			NULL,						CVAR_NONE,										qfalse )	// xenjk: ms between MOVE prints of human players' moves (g_active.c); 0 off
XCVAR_DEF( g_chute,						"",				G_ChuteConfigChanged,		CVAR_SYSTEMINFO|CVAR_ARCHIVE,					qfalse )	// xenjk: "key value ..." skydive/parachute handling over bg_chute.c's defaults
XCVAR_DEF( g_airship,					"0",				NULL,						CVAR_ARCHIVE|CVAR_LATCH,						qfalse )	// xenjk: drop airship path: auto, 0, or "cx cy cz radius lapSeconds" (next map)
XCVAR_DEF( g_airshipPath,				"",				G_AirshipPathChanged,		CVAR_SYSTEMINFO|CVAR_ROM,						qfalse )	// xenjk: the path in use (set by the server)
XCVAR_DEF( g_destroyer,					"auto",		NULL,						CVAR_ARCHIVE|CVAR_LATCH,						qfalse )	// xenjk: the drop destroyer: 0, auto, or "x y z [yaw]" (next map)
XCVAR_DEF( g_bladeMode,					"1",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: MGR-style Blade Mode (g_blademode.c): 0 off, 1 in the EVA only, 2 also on foot with a saber
XCVAR_DEF( g_bladeModeScale,			"0.15",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: timescale during Blade Mode slow-motion
XCVAR_DEF( g_bladeModeRange,			"160",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: base cut reach in game units (scales with iModelScale)
XCVAR_DEF( g_bladeModeDebug,			"0",		NULL,						CVAR_NONE,										qfalse )	// xenjk: log Blade Mode slice events
XCVAR_DEF( g_evaScale,					"46.0",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: default EVA Unit-01 world scale (46.0 = 2,944 u / 80 m canon)
XCVAR_DEF( g_evaSpeedScale,				"2.2",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: EVA Unit-01 run speed multiplier
XCVAR_DEF( g_evaJumpScale,				"2.0",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: EVA Unit-01 jump impulse multiplier
XCVAR_DEF( g_evaGiantMove,				"1",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: piloted EVA steps over 240 u and is slow to start and stop; holds giants apart (0: the pilot's own movement, older captures)
XCVAR_DEF( g_evaBodyRadius,				"7.5",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: EVA body radius x its scale; a Kaiju keeps the piloted EVA this far outside its own body
XCVAR_DEF( g_evaScaffold,				"1",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: spawn NERV maintenance scaffolding gantry around parked EVA
XCVAR_DEF( g_evaCockpitCutin,			"1",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: include Beat B LCL cockpit cut-in during boarding (0 = jump straight from Entry Plug lock into EVA activation)
XCVAR_DEF( g_kaijuScale,				"58.0",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: default Heisei Gojira world scale (58.0 = 3,712 u / 100 m canon)
XCVAR_DEF( g_kaijuHealth,				"2500",		NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: default Heisei Gojira health
XCVAR_DEF( g_kaijuAggroRange,			"60000",	NULL,						CVAR_ARCHIVE,									qfalse )	// xenjk: a fighting Kaiju goes for players this close (an EVA pilot first)
XCVAR_DEF( g_kaijuDebug,				"0",		NULL,						CVAR_NONE,										qfalse )	// xenjk: log a fighting Kaiju's actions and walks
XCVAR_DEF( g_destroyerPath,				"",				G_DestroyerPathChanged,		CVAR_SYSTEMINFO|CVAR_ROM,						qfalse )	// xenjk: where it is (set by the server)
XCVAR_DEF( g_moveStyle,					"2",			NULL,						CVAR_ARCHIVE,									qtrue )	// xenjk: human players' movement, 0 stock, 1 CPM (TaystJK/japro), 2 freestyle (CPM + JKA acrobatics + no force cost)
XCVAR_DEF( g_needpass,					"0",			NULL,						CVAR_SERVERINFO|CVAR_ROM,						qfalse )
XCVAR_DEF( g_noSpecMove,				"0",			NULL,						CVAR_SERVERINFO,								qtrue )
XCVAR_DEF( g_npcspskill,				"0",			NULL,						CVAR_ARCHIVE|CVAR_INTERNAL,						qfalse )
XCVAR_DEF( g_password,					"",				NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_powerDuelEndHealth,		"90",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_powerDuelStartHealth,		"150",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_privateDuel,				"1",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_randFix,					"1",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_restarted,					"0",			NULL,						CVAR_ROM,										qfalse )
XCVAR_DEF( g_saberBladeFaces,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_saberDamageScale,			"1",			NULL,						CVAR_ARCHIVE,									qtrue )
#ifdef DEBUG_SABER_BOX
XCVAR_DEF( g_saberDebugBox,				"0",			NULL,						CVAR_CHEAT,										qfalse )
#endif
#ifndef FINAL_BUILD
XCVAR_DEF( g_saberDebugPrint,			"0",			NULL,						CVAR_CHEAT,										qfalse )
#endif
XCVAR_DEF( g_saberDmgDelay_Idle,		"350",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberDmgDelay_Wound,		"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberDmgVelocityScale,		"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberLockFactor,			"2",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberLocking,				"1",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberLockRandomNess,		"2",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_saberRealisticCombat,		"0",			NULL,						CVAR_CHEAT,										qfalse )
XCVAR_DEF( g_saberRestrictForce,		"0",			NULL,						CVAR_ARCHIVE,									qfalse )
// g_saberSpear: 1 throws the saber like a spear (g_saberspear.c): point first, fast, not steered; a kill with a
// wall close behind pins the body to the wall for g_saberSpearPinMs. 0 is the stock spinning throw.
XCVAR_DEF( g_saberSpear,				"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberSpearDamage,			"100",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberSpearPinMs,			"1500",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberSpearPinRange,		"128",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberSpearSpeed,			"1400",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberTraceSaberFirst,		"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_saberWallDamageScale,		"0.4",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_securityLog,				"1",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_showDuelHealths,			"0",			NULL,						CVAR_SERVERINFO,								qfalse )
XCVAR_DEF( g_siegeRespawn,				"20",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_siegeTeam1,				"none",			NULL,						CVAR_ARCHIVE|CVAR_SERVERINFO,					qfalse )
XCVAR_DEF( g_siegeTeam2,				"none",			NULL,						CVAR_ARCHIVE|CVAR_SERVERINFO,					qfalse )
XCVAR_DEF( g_siegeTeamSwitch,			"1",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE,					qfalse )
XCVAR_DEF( g_slowmoDuelEnd,				"0",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_smoothClients,				"1",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_spawnInvulnerability,		"3000",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_speed,						"250",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_statLog,					"0",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_statLogFile,				"statlog.log",	NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_stepSlideFix,				"1",			NULL,						CVAR_SERVERINFO,								qtrue )
XCVAR_DEF( g_synchronousClients,		"0",			NULL,						CVAR_SYSTEMINFO,								qfalse )
XCVAR_DEF( g_teamAutoJoin,				"0",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_teamForceBalance,			"0",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_timeouttospec,				"70",			NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_userinfoValidate,			"25165823",		NULL,						CVAR_ARCHIVE,									qfalse )
XCVAR_DEF( g_useWhileThrowing,			"1",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( g_voteDelay,					"3000",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( g_warmup,					"20",			NULL,						CVAR_ARCHIVE,									qtrue )
XCVAR_DEF( g_weaponDisable,				"0",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_LATCH,		qtrue )
XCVAR_DEF( g_weaponRespawn,				"5",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( gamedate,					SOURCE_DATE,	NULL,						CVAR_ROM,										qfalse )
XCVAR_DEF( gamename,					JK_VERSION,		NULL,						CVAR_SERVERINFO|CVAR_ROM,						qfalse )
XCVAR_DEF( pmove_fixed,					"0",			NULL,						CVAR_SYSTEMINFO|CVAR_ARCHIVE,					qtrue )
XCVAR_DEF( pmove_float,					"0",			NULL,						CVAR_SYSTEMINFO|CVAR_ARCHIVE,					qtrue )
XCVAR_DEF( pmove_msec,					"8",			NULL,						CVAR_SYSTEMINFO|CVAR_ARCHIVE,					qtrue )
XCVAR_DEF( RMG,							"0",			NULL,						CVAR_NONE,										qtrue )
XCVAR_DEF( sv_cheats,					"1",			NULL,						CVAR_NONE,										qfalse )
XCVAR_DEF( sv_fps,						"40",			NULL,						CVAR_ARCHIVE|CVAR_SERVERINFO,					qtrue )
XCVAR_DEF( sv_maxclients,				"8",			NULL,						CVAR_SERVERINFO|CVAR_LATCH|CVAR_ARCHIVE,		qfalse )
XCVAR_DEF( timelimit,					"0",			NULL,						CVAR_SERVERINFO|CVAR_ARCHIVE|CVAR_NORESTART,	qtrue )

#undef XCVAR_DEF
