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

#ifdef XCVAR_PROTO
	#define XCVAR_DEF( name, defVal, update, flags ) extern vmCvar_t name;
#endif

#ifdef XCVAR_DECL
	#define XCVAR_DEF( name, defVal, update, flags ) vmCvar_t name;
#endif

#ifdef XCVAR_LIST
	#define XCVAR_DEF( name, defVal, update, flags ) { & name , #name , defVal , update , flags },
#endif

XCVAR_DEF( bg_fighterAltControl,				"0",					NULL,					CVAR_SYSTEMINFO )
XCVAR_DEF( broadsword,							"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_animBlend,						"1",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_animSpeed,						"1",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_aimFeedback,					"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_aimFeedbackCapture,			"0",					NULL,					CVAR_TEMP )
XCVAR_DEF( cg_aimFeedbackEnvelope,			"0",					NULL,					CVAR_TEMP )
XCVAR_DEF( cg_aimFeedbackLesson,			"0",					NULL,					CVAR_TEMP )
XCVAR_DEF( cg_aimFeedbackLessonTime,		"1217444",				NULL,					CVAR_TEMP )
XCVAR_DEF( cg_aimFeedbackReview,			"0",					NULL,					CVAR_TEMP )
XCVAR_DEF( cg_concTraceDistance,			"256",				NULL,					CVAR_TEMP )
XCVAR_DEF( cg_concTraceVisual,				"0",					NULL,					CVAR_TEMP )
XCVAR_DEF( cg_auraShell,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_autoSwitch,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_bikeFrontArm,					"1",					NULL,					CVAR_NONE )	// the front suspension bone follows the ground (cg_bike.c)
XCVAR_DEF( cg_bikeSeatDebug,					"0",					NULL,					CVAR_NONE )	// ms between bike rider fit prints (cg_bike.c); 0 off
XCVAR_DEF( cg_bobPitch,							"0.002",				NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_bobRoll,							"0.002",				NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_bobUp,							"0.005",				NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_cameraOrbit,						"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_cameraOrbitDelay,					"50",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_cameraShake,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_centerTime,						"3",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_chatBeep,							"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_chatBox,							"10000",				NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_chatBoxHeight,					"350",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_crosshairHealth,					"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_crosshairSize,					"24",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_crosshairX,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_crosshairY,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_currentSelectedPlayer,			"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_beDrainVisual,					"1",					NULL,					CVAR_ARCHIVE )	// base_enhanced protocol (cg_be.c)
XCVAR_DEF( cg_draw2D,							"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_draw3DIcons,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawAmmoWarning,					"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawCrosshair,					"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawCrosshairNames,				"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawEnemyInfo,					"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawForceTimers,					"1",					NULL,					CVAR_ARCHIVE )	// base_enhanced protocol (cg_be.c)
XCVAR_DEF( cg_drawFPS,							"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawFriend,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawGun,							"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawIcons,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawRadar,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawRewards,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawScores,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawSnapshot,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_soundIndicators,					"0",					NULL,					CVAR_ARCHIVE )	// parked, off by default
XCVAR_DEF( cg_soundIndicatorScale,				"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_soundIndicatorRadar,				"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawStatus,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawTeamOverlay,					"0",					CG_TeamOverlayChange,	CVAR_ARCHIVE )
XCVAR_DEF( cg_drawTimer,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_drawVehLeadIndicator,				"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_dynamicCrosshair,					"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_dynamicCrosshairPrecision,		"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_debugAnim,						"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_debugGun,							"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_debugSaber,						"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_debugPosition,					"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_debugEvents,						"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_duelHeadAngles,					"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_dismember,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_gore,							"1",					NULL,					CVAR_ARCHIVE )	// cg_gore.c: 0 off, 1 blood, 2 heavy
XCVAR_DEF( cg_goreSaber,						"1",					NULL,					CVAR_ARCHIVE )	// 0: saber wounds stay cauterised
XCVAR_DEF( cg_gorePools,						"1",					NULL,					CVAR_ARCHIVE )	// 0: no pools under the dead (cg_gore_pool.c)
XCVAR_DEF( cg_goreLook,						"2",					NULL,					CVAR_ARCHIVE )	// blood art: 1 flat stains (v1), 2 spatter spots: mist, spray, wall drips, wet shine (v2)
XCVAR_DEF( cg_goreDebug,						"0",					NULL,					CVAR_NONE )	// prints sprays and landings
XCVAR_DEF( cg_goreTime,						"90",					NULL,					CVAR_ARCHIVE )	// seconds a blood mark lasts
XCVAR_DEF( cg_deferPlayers,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_errorDecay,						"100",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_fallingBob,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_footsteps,						"3",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_forceModel,					"0",					CG_ForceModelChange,			CVAR_ARCHIVE )
XCVAR_DEF( cg_modelWarm,					"1",					NULL,							CVAR_ARCHIVE )	// xenjk: another player's new model loads over several frames while their old one stays (the engine's R_WarmModel); 0 = all at once
XCVAR_DEF( cg_modelWarmTimeout,				"10000",				NULL,							CVAR_ARCHIVE )	// xenjk: ms a model warm-up may take before the model registers anyway
XCVAR_DEF( cg_enemyModel,					"",						CG_ForceModelChange,			CVAR_ARCHIVE )
XCVAR_DEF( cg_movie,						"0",					CG_ForceModelChange,			CVAR_ARCHIVE )	// cg_movie.c: recording mode: no HUD (kill feed, chat, centre prints), cg_movieModels, cg_movieMapRemap, kill beep
XCVAR_DEF( cg_movieModels,					"",						CG_ForceModelChange,			CVAR_ARCHIVE )	// cg_movie: text file of "model[/skin]" lines; stock or missing player models are drawn as one of them, picked by player name
XCVAR_DEF( cg_movieMapRemap,				"",						NULL,							CVAR_ARCHIVE )	// cg_movie: "map=other ..." loads other in place of map (same collision); read at map load
XCVAR_DEF( cg_movieKillSound,				"sound/xen_movie/killbeep",	NULL,						CVAR_ARCHIVE )	// cg_movie: played when the viewed player kills someone ("" = none)
XCVAR_DEF( cg_movieAnnouncer,				"1",					NULL,							CVAR_ARCHIVE )	// cg_movie: 0 = the announcer channel is silent (CTF flag calls, countdowns, rewards); other sounds play
XCVAR_DEF( cg_movieFeedTime,				"0",					NULL,							CVAR_ARCHIVE )	// cg_movie: ms a kill feed line stays at the top left (0 = no feed)
XCVAR_DEF( cg_movieGore,					"1",					NULL,							CVAR_ARCHIVE )	// cg_movie: demos lack the server's g_gore parts: explosive kills throw 1-3 limbs and meat, saber kills cut a limb (client-made)
XCVAR_DEF( cg_movieGibScale,				"1.8",					NULL,							CVAR_ARCHIVE )	// cg_movie: size of the meat chunks an explosive kill throws (1 = as in play)
XCVAR_DEF( cg_movieGibSpeed,				"1.5",					NULL,							CVAR_ARCHIVE )	// cg_movie: launch speed of a kill's chunks and limbs (clear of the explosion)
XCVAR_DEF( cg_movieAirHeight,			"24",					NULL,							CVAR_ARCHIVE )	// cg_movie: an air (a projectile's direct hit on a victim off the ground) needs this much clear space under the feet; only airs burst into pieces, and the kill reads "You aired X"
XCVAR_DEF( cg_movieAbsorb,				"1",					NULL,							CVAR_ARCHIVE )	// cg_movie: force absorb, protect and team heal/energize drawn as a plain sheen in their colour (xen_movie/absorb), not the swirling or mottled stock shells
XCVAR_DEF( cg_movieKillCam,				"1",					NULL,							CVAR_ARCHIVE )	// cg_movie: around each kill in cg_movieKills the camera goes to the victim (0 = off)
XCVAR_DEF( cg_movieKills,					"",						NULL,							CVAR_TEMP )		// cg_movie: the clip's kills, "time:victim:air[:missile:fired] ..." (cg.time ms; air 1: stay on the point of impact; the killing projectile's entity and launch time), from a cg_movieKillLog pass
XCVAR_DEF( cg_movieKillLog,				"0",					NULL,							CVAR_TEMP )		// cg_movie: print "movie kill: time victim attacker mod air" for the viewed player's kills and "movie hit: time victim missile fired" for projectile hits on players
XCVAR_DEF( cg_movieKillLead,				"900",					NULL,							CVAR_ARCHIVE )	// cg_movie kill cam: ms on the victim before the kill
XCVAR_DEF( cg_movieKillHold,				"1600",					NULL,							CVAR_ARCHIVE )	// cg_movie kill cam: ms on the victim after the kill
XCVAR_DEF( cg_movieKillSlow,				"0.35",					NULL,							CVAR_ARCHIVE )	// cg_movie kill cam: time scale across the hit (1 = no slow motion)
XCVAR_DEF( cg_movieKillFov,				"70",					NULL,							CVAR_ARCHIVE )	// cg_movie kill cam: the shot's horizontal fov
XCVAR_DEF( cg_movieKillDist,				"140",					NULL,							CVAR_ARCHIVE )	// cg_movie kill cam: the camera's distance from the victim (units)
XCVAR_DEF( cg_movieKillChase,				"1",					NULL,							CVAR_ARCHIVE )	// cg_movie kill cam: ride behind the killing projectile from the shot to the hit (0 = victim only)
XCVAR_DEF( cg_movieKillChaseSlow,			"0.5",					NULL,							CVAR_ARCHIVE )	// cg_movie kill cam: time scale while riding the projectile
XCVAR_DEF( cg_movieIconSize,				"28",					NULL,							CVAR_ARCHIVE )	// cg_movie: team icons keep this height on screen (pixels at 1080p; 0 = the stock size in the world)
XCVAR_DEF( cg_movieTeamIcons,			"0",					NULL,							CVAR_ARCHIVE )	// cg_movie: 1 = the team icon (red, blue) over every player in team games; 0 = over teammates only, as in play
XCVAR_DEF( cg_movieChatScale,				"0.5",					NULL,							CVAR_ARCHIVE )	// cg_movie: chat text scale (play: 0.65)
XCVAR_DEF( cg_movieChatAlpha,				"0.75",					NULL,							CVAR_ARCHIVE )	// cg_movie: chat text opacity, drawn with a shadow instead of an outline
XCVAR_DEF( cg_movieShellDebug,			"0",					NULL,							CVAR_NONE )	// cg_movie: 1 prints each extra body pass (team power, protect, absorb, rage...) as it draws, 2 also skips them all
XCVAR_DEF( cg_movieGlow,					"0",						NULL,							CVAR_ARCHIVE )	// cg_movie: team-coloured outline on other players (strength; 0 = off, the default; past ~0.5 the grade turns the additive rim white)
XCVAR_DEF( cg_movieGlowTeam,				"1",  					NULL,							CVAR_ARCHIVE )	// cg_movie: teammates' outline strength, as a part of cg_movieGlow (1: both teams read alike)
XCVAR_DEF( cg_movieGlowSize,				"0.03",					NULL,							CVAR_ARCHIVE )	// cg_movie: outline growth per 1000 u of distance (0.015..0.08 of the model)
XCVAR_DEF( cg_movieGlowPush,				"12",					NULL,							CVAR_ARCHIVE )	// cg_movie: the outline drawn two-sided this many units behind the body (only its rim shows); 0 = the old back-face hull
XCVAR_DEF( cg_movieFlag,					"1",					NULL,							CVAR_ARCHIVE )	// cg_movie: carried flags are the cloth banner models/flags/xen_flag (lit, simulated); 0 = the stock flag
XCVAR_DEF( cg_movieFlagLight,				"0",					NULL,							CVAR_ARCHIVE )	// cg_movie: 1 = the team-coloured light every flag carrier casts (stock); 0 = none
XCVAR_DEF( cg_movieFlagLean,				"12",					NULL,							CVAR_ARCHIVE )	// cg_movie flag: degrees the pole leans back
XCVAR_DEF( cg_movieFlagBack,				"6",					NULL,							CVAR_ARCHIVE )	// cg_movie flag: pole foot this far behind the lower back (u)
XCVAR_DEF( cg_movieFlagRight,				"0",					NULL,							CVAR_ARCHIVE )	// cg_movie flag: pole foot this far to the carrier's right (u)
XCVAR_DEF( cg_movieFlagDrop,				"10",					NULL,							CVAR_ARCHIVE )	// cg_movie flag: pole foot this far under the lumbar bolt (u)
XCVAR_DEF( cg_movieFlagYaw,				"0",					NULL,							CVAR_ARCHIVE )	// cg_movie flag: model yaw correction (deg)
XCVAR_DEF( cg_movieFlagNear,				"30",					NULL,							CVAR_ARCHIVE )	// cg_movie flag: not drawn while the banner's middle is this close to the camera (u)
XCVAR_DEF( cg_movieFlagLog,				"0",					NULL,							CVAR_TEMP )		// cg_movie flag: print "movie flag: time client team distance [viewed]" twice a second per drawn carrier
XCVAR_DEF( cg_movieFlagDebug,				"0",					NULL,							CVAR_TEMP )		// cg_movie flag test: the viewed player carries a flag (1 red, 2 blue)
XCVAR_DEF( cg_enemyColors,					"",						NULL,							CVAR_ARCHIVE )
XCVAR_DEF( cg_fov,								"80",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_fovAspectAdjust,					"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_fovViewmodel,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_fovViewmodelAdjust,				"1",					NULL,					CVAR_ARCHIVE )
#if 0
XCVAR_DEF( cg_fpls,								"0",					NULL,					CVAR_NONE )
#endif
XCVAR_DEF( cg_g2TraceLod,						"2",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_ghoul2Marks,						"16",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_gunX,								"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_gunY,								"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_gunZ,								"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_hudCharAspect,					"1",					NULL,					CVAR_ARCHIVE )	// xenjk: charset HUD text (fps, timer...) keeps its 4:3 shape on wide screens (0 = stretched)
XCVAR_DEF( cg_loadingFit,						"1",					NULL,					CVAR_ARCHIVE )	// xenjk: loading-screen levelshot on wide windows: 1 crop to fill, 2 fit with bars, 0 stretched
XCVAR_DEF( cg_hudCharset,						"gfx/2d/charsgrid_hd",	NULL,					CVAR_ARCHIVE|CVAR_LATCH )	// xenjk: high-resolution charset with the stock layout; stock gfx/2d/charsgrid_med when missing or ""
XCVAR_DEF( cg_hudFiles,							"ui/jahud.txt",			NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_jumpSounds,						"0",					NULL,					CVAR_ARCHIVE )	// 1 jump sounds for everyone, 2 for other players only
XCVAR_DEF( cg_lagometer,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_marks,							"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_noPlayerAnims,					"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_noPredict,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_noProjectileTrail,				"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_noTaunt,							"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_oldPainSounds,					"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_predictItems,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_renderToTextureFX,				"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_repeaterOrb,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_runPitch,							"0.002",				NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_runRoll,							"0.005",				NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_saberClientVisualCompensation,	"1",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_saberContact,						"1",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_saberDynamicMarks,				"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_saberDynamicMarkTime,				"60000",				NULL,					CVAR_NONE )
XCVAR_DEF( cg_saberModelTraceEffect,			"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_saberTrail,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_scoreboardBots,					"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_scorePlums,						"1",					NULL,					CVAR_ARCHIVE|CVAR_USERINFO )	// 2+: the server sends a dmg log line per hit
XCVAR_DEF( cg_stereoSeparation,					"0.4",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_shadows,							"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_simpleItems,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_showMiss,							"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_showVehBounds,					"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_showVehMiss,						"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_cameraFPS,							"125",					NULL,					CVAR_ARCHIVE )	// xenjk: third-person damping as at a steady N fps (EternalJK); 0: the stock code
XCVAR_DEF( cg_smoothCamera,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_smoothClients,					"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_snapshotTimeout,					"10",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_speedTrail,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_stats,							"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_teamChatBeep,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_teamChatsOnly,					"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_thirdPerson,						"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_thirdPersonAlpha,					"1.0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_thirdPersonAngle,					"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_thirdPersonCameraDamp,			"0.3",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_thirdPersonHorzOffset,			"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( cg_thirdPersonPitchOffset,			"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_chuteCamRange,					"220",					NULL,					CVAR_ARCHIVE )	// xenjk: third-person range while skydiving / under canopy (cg_chute.c)
XCVAR_DEF( cg_chuteDebug,					"0",					NULL,					CVAR_NONE )		// xenjk: ms between "chute" log lines (flags, origin, velocity); 0 off
XCVAR_DEF( cg_chuteThirdPerson,				"1",					NULL,					CVAR_ARCHIVE )	// xenjk: third person for the whole drop
XCVAR_DEF( g_chute,							"",						CG_ChuteConfigChanged,	CVAR_NONE )		// xenjk: the server's handling (systeminfo), for prediction
XCVAR_DEF( g_airshipPath,					"",						CG_AirshipPathChanged,	CVAR_NONE )		// xenjk: the server's airship path (systeminfo)
XCVAR_DEF( g_destroyerPath,					"",						CG_DestroyerPathChanged,	CVAR_NONE )		// xenjk: where the server's destroyer is (systeminfo)
XCVAR_DEF( cg_bladeModeCamRange,			"78",					NULL,					CVAR_ARCHIVE )	// xenjk: third-person range while in Blade Mode (cg_blademode.c)
XCVAR_DEF( cg_bladeModeCamSide,				"20",					NULL,					CVAR_ARCHIVE )	// xenjk: right-shoulder camera offset in Blade Mode
XCVAR_DEF( cg_bladeModeTint,				"1",					NULL,					CVAR_ARCHIVE )	// xenjk: cool cyan tint & bars in Blade Mode
XCVAR_DEF( cg_bladeModeGuide,				"1",					NULL,					CVAR_ARCHIVE )	// xenjk: 3D glowing cut-plane guide ribbon in Blade Mode
XCVAR_DEF( cg_bladeModeSearWidth,			"2.4",					NULL,					CVAR_ARCHIVE )	// xenjk: bloody cut rim width on sliced halves (world units)
XCVAR_DEF( cg_bladeModeDemoScale,			"0.22",					NULL,					CVAR_NONE )		// xenjk: timescale during demo playback (use ~4.5 for CL_VideoRecording slow-mo)
XCVAR_DEF( cg_bladeModeDebug,				"0",					NULL,					CVAR_NONE )		// xenjk: log Blade Mode client slice info
XCVAR_DEF( cg_evaCockpitCutin,				"1",					NULL,					CVAR_ARCHIVE )	// xenjk: Beat B Entry Plug cockpit cut-in during EVA boarding (cg_eva.c)
XCVAR_DEF( cg_evaCamRange,					"460",					NULL,					CVAR_ARCHIVE )	// xenjk: third-person camera distance while piloting EVA at 8x scale
XCVAR_DEF( cg_evaCamLift,					"240",					NULL,					CVAR_ARCHIVE )	// xenjk: third-person camera target height while piloting EVA at 8x scale
XCVAR_DEF( cg_evaSaberColor,				"1",					NULL,					CVAR_ARCHIVE )	// xenjk: EVA giant lightsaber color (0=blue, 1=green, 2=red, 3=purple, 4=orange, 5=yellow)
XCVAR_DEF( cg_evaSpearCam,					"1",					NULL,					CVAR_ARCHIVE )	// xenjk: cinematic tracking camera during giant EVA saber-spear throw & Star Destroyer pin
XCVAR_DEF( cg_thirdPersonRange,					"80",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_trueView,						"0",					NULL,					CVAR_ARCHIVE )	// xenjk: true first person: the own body drawn, the camera at its eyes (1 weapon in hand, 2 view model for guns; cg_trueview.c)
XCVAR_DEF( cg_trueViewLean,					"0",					NULL,					CVAR_ARCHIVE )	// xenjk: cg_trueView camera, units out over the chest when looking straight down (scaled by the pitch's sine)
XCVAR_DEF( cg_trueViewDebug,					"0",					NULL,					CVAR_NONE )		// xenjk: cg_trueView: 1 prints each frame's raw and eased eye offset (TVEYE)
XCVAR_DEF( cg_trueViewForward,				"2",					NULL,					CVAR_ARCHIVE )	// xenjk: cg_trueView camera, units ahead of the eyes along the view
XCVAR_DEF( cg_trueViewTumble,				"60",					NULL,					CVAR_ARCHIVE )	// xenjk: cg_trueView: degrees the pelvis-to-eyes line may lean before the body counts as tumbling (flip, roll) and is hidden from the eyes; 0: never
XCVAR_DEF( cg_trueViewSmooth,				"60",					NULL,					CVAR_ARCHIVE )	// xenjk: cg_trueView camera, ms the eye offset eases over (the animation's bob); 0: none
XCVAR_DEF( cg_trueViewSpine,				"0.3",					NULL,					CVAR_ARCHIVE )	// xenjk: cg_trueView: share of the stock downward spine bend the own body keeps (0: upright, 1: stock); the chest stays under the eyes
XCVAR_DEF( cg_thirdPersonSpecialCam,			"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_thirdPersonTargetDamp,			"0.5",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_thirdPersonVertOffset,			"16",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_thirdPersonStepSmooth,			"1",					NULL,					CVAR_ARCHIVE )	// xenjk: the third-person camera eases through steps as first person does; 0: it follows the pop
XCVAR_DEF( cg_thirdPersonVertSpring,			"50",					NULL,					CVAR_ARCHIVE )	// xenjk: ms of the critically damped spring the third-person camera's height follows; 0: none
XCVAR_DEF( cg_thirdPersonHopFollow,			"1",					NULL,					CVAR_ARCHIVE )	// xenjk: the part of a hop's rise (first 64 u) the third-person camera follows; 1: all
XCVAR_DEF( cg_timescaleFadeEnd,					"1",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_timescaleFadeSpeed,				"0",					NULL,					CVAR_NONE )
XCVAR_DEF( cg_viewsize,							"100",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_weaponBob,						"1",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( cg_xenAnims,						"1",					NULL,					CVAR_ARCHIVE )	// xenjk: humanoid models whose GLA holds the frames play the _humanoid_xen animation set (display only; gameplay keeps the stock set); 0 = the stock set
XCVAR_DEF( cl_paused,							"0",					NULL,					CVAR_ROM )
XCVAR_DEF( com_buildScript,						"0",					NULL,					CVAR_NONE )
XCVAR_DEF( com_cameraMode,						"0",					NULL,					CVAR_CHEAT )
XCVAR_DEF( com_optvehtrace,						"0",					NULL,					CVAR_NONE )
XCVAR_DEF( debugBB,								"0",					NULL,					CVAR_NONE )
XCVAR_DEF( forcepowers,							DEFAULT_FORCEPOWERS,	NULL,					CVAR_USERINFO|CVAR_ARCHIVE )
XCVAR_DEF( g_synchronousClients,				"0",					NULL,					CVAR_SYSTEMINFO )
XCVAR_DEF( model,								DEFAULT_MODEL,			NULL,					CVAR_USERINFO|CVAR_ARCHIVE )
XCVAR_DEF( pmove_fixed,							"0",					NULL,					CVAR_SYSTEMINFO )
XCVAR_DEF( pmove_float,							"0",					NULL,					CVAR_SYSTEMINFO )
XCVAR_DEF( pmove_msec,							"8",					NULL,					CVAR_SYSTEMINFO )
XCVAR_DEF( r_autoMap,							"0",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( r_autoMapX,							"496",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( r_autoMapY,							"32",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( r_autoMapW,							"128",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( r_autoMapH,							"128",					NULL,					CVAR_ARCHIVE )
XCVAR_DEF( sv_running,							"0",					CG_SVRunningChange,		CVAR_ROM )
XCVAR_DEF( teamoverlay,							"0",					NULL,					CVAR_ROM|CVAR_USERINFO )
XCVAR_DEF( timescale,							"1",					NULL,					CVAR_CHEAT )
XCVAR_DEF( ui_about_gametype,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_fraglimit,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_capturelimit,				"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_duellimit,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_timelimit,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_maxclients,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_dmflags,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_mapname,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_hostname,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_needpass,					"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_about_botminplayers,				"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_myteam,							"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm1_c0_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm1_c1_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm1_c2_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm1_c3_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm1_c4_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm1_c5_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm1_cnt,							"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm2_c0_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm2_c1_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm2_c2_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm2_c3_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm2_c4_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm2_c5_cnt,						"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm2_cnt,							"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
XCVAR_DEF( ui_tm3_cnt,							"0",					NULL,					CVAR_ROM|CVAR_INTERNAL )
#undef XCVAR_DEF
