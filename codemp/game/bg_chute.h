/*
===========================================================================
bg_chute.h -- skydiving, the ram-air parachute and the drop airship, shared by game and cgame (predicted)

States live in eFlags (networked to every client through the entity state):
  EF_SKYDIVE  falling belly-down with air control; Jump opens the chute
  EF_CHUTE    under an open canopy; mouse heading, W faster, S brake, A/D slip, Jump cuts away
  EF_AIRSHIP  aboard the drop airship; the ship carries the player, Jump leaves it into a skydive
  EF_SWING    web swinging (Use held in the air): a rigid rope to ps.lastHitLoc (sent to others as s.origin2)
  EF_SWUNG    airborne after a swing: the landing is soft

The airship flies a fixed circle given by g_airship; its pose is a pure function of time, so the server, the
predicting client and every other client agree on it without any entity being sent.
===========================================================================
*/
#pragma once

#include "qcommon/q_shared.h"

typedef struct chuteParams_s {
	int		enabled;		// 0: no skydive from ordinary falls (the airship still drops you)
	float	enterSpeed;		// a fall faster than this (u/s down) ...
	float	enterClear;		// ... with at least this much air below becomes a skydive
	float	autoDeploy;		// the chute opens by itself with this little air below (0: never)
	float	bellyTerminal;	// belly-down terminal speed (u/s)
	float	diveTerminal;	// head-down dive terminal speed (W held, looking down)
	float	trackSpeed;		// horizontal speed the skydiver can track at
	float	trackRate;		// how fast the skydive's horizontal speed follows the stick (1/s)
	float	glideSpeed, glideSink;	// canopy, hands off
	float	fastSpeed, fastSink;	// canopy, W held
	float	slowSpeed, slowSink;	// canopy, S held (brakes)
	float	slipSpeed;		// canopy sideways slip from A/D
	float	turnRate;		// canopy heading follows the view at this rate (deg/s)
	float	openTime;		// seconds for the canopy to bite (velocity time constant while it opens)
	float	flyTau;			// canopy velocity time constant once open (s)
	float	cutawayClear;	// air needed below to cut away back into a skydive

	// web swing (Use held in the air)
	int		swing;			// 0: Use does nothing special in the air
	float	swingRange;		// anchors are searched this far
	float	swingLength;	// preferred rope length (the anchor search scores against it)
	float	swingGravity;	// gravity multiplier on the rope (snappier arcs than real)
	float	swingPump;		// W: acceleration along the arc (u/s^2)
	float	swingMinSpeed;	// a new web tugs a slower rider up to this along the arc
	float	swingTug;		// that tug's acceleration (u/s^2; with gravity it takes ~0.25 s from a standstill)
	float	swingMaxSpeed;	// speed cap on the rope
	float	swingTurn;		// the swing's heading follows the view at this rate (deg/s)
	float	swingStrafe;	// A/D sideways acceleration (u/s^2)
	float	swingClear;		// the lowest point of the arc stays this far over the ground under the anchor
	float	swingReel;		// how fast the rope shortens to keep that clearance (u/s)
	float	swingRelease;	// upward pop when Use is let go (u/s)
	float	swingLaunch;	// Jump on the rope: upward launch (u/s), with a flip
} chuteParams_t;

typedef struct bgAirship_s {
	int		active;
	vec3_t	center;			// circle centre; z is the flight altitude
	float	radius;
	float	periodMs;		// one lap
} bgAirship_t;

typedef struct bgDestroyer_s {
	int		active;
	vec3_t	origin;			// the model's origin (the hangar opening is 810 u under it)
	int		quarter;		// yaw in quarter turns (the hangar boxes stay axis-aligned)
} bgDestroyer_t;

extern chuteParams_t	bg_chute;
extern int			bg_chuteCheats;	// sv_cheats, kept by each module: the web swing needs it
extern bgAirship_t		bg_airship;
extern bgDestroyer_t	bg_destroyer;

// Parse "key value ..." pairs over the defaults (NULL or "" gives the defaults).
void		BG_ChuteConfig( const char *params );
// "cx cy cz radius lapSeconds", or "" / "0" for no airship.
void		BG_AirshipConfig( const char *path );

// The airship's pose at a time (ms). origin is the model origin; yaw in degrees.
qboolean	BG_AirshipPose( int timeMs, vec3_t origin, vec3_t velocity, float *yaw );
// Where a boarded client stands (the open ramp at the stern), and the ship's velocity there.
qboolean	BG_AirshipDeck( int timeMs, int clientNum, vec3_t origin, vec3_t velocity, float *yaw );

// The destroyer: a fixed ship over the map ("x y z [yaw]", from g_destroyerPath). Its dorsal hull from mid-ship to
// the bow tip is a deck (a height grid pmove clips against, on both sides); stepping off it is a skydive.
void		BG_DestroyerConfig( const char *path );
float		BG_DestroyerYaw( void );
void		BG_DestroyerToWorld( const vec3_t local, vec3_t out );
qboolean	BG_DestroyerStart( vec3_t origin, float *yaw );	// where /destroyer puts a player
float		BG_DestroyerDeckTop( float x, float y );	// deck height in the ship frame (-1e9 where there is none)
#define DESTROYER_MODEL_SCALE	50.0f	// models/xenjk/destroyer/part*.md3 are stored at 1/50 (make_destroyer.py STORE)
#define DESTROYER_SPAWN_X		16000.0f	// /destroyer: on the centre ridge, ~3,800 u short of the bow tip
#define DESTROYER_PARTS			4

// Ship model frame: +x forward. The stern ramp lip the riders stand on.
#define AIRSHIP_DECK_X		(-860.0f)
#define AIRSHIP_DECK_Z		(-250.0f)

#ifdef BG_CHUTE_PMOVE
void		BG_DestroyerPmoveBegin( struct pmove_s *pmove );	// Pmove: clip against the deck for this move
void		BG_DestroyerPmoveEnd( struct pmove_s *pmove );
// pmove hooks (bg_pmove.c)
qboolean	PM_ChuteUpdate( void );	// transitions; qtrue when aboard the airship (no other movement this frame)
qboolean	PM_ChuteFlying( void );	// skydive or canopy: PM_ChuteMove replaces the air move
void		PM_ChuteMove( void );
qboolean	PM_ChuteLand( void );	// from PM_CrashLand: qtrue when the canopy (or a swing) took the landing
#endif
