// Declared fixture defender (bot2_defender.c): one enemy bot that holds a post
// and pushes or pulls the movement runner into lethal hurt volumes.
#ifndef BOT2_DEFENDER_H
#define BOT2_DEFENDER_H

// True for the declared defender client (Defender_v2) in a movement-only world.
qboolean Bot2_DefenderIs(int clientNum);
// The enemy-flag keep-out box of an armed base or chase D (1, flag origin and box in hull-origin space),
// else 0; *mode is bot_defenderFlagKeepOutRoute (1 forbidden volume, 2 the old body lattice, 0 neither).
int Bot2_DefenderKeepOutBox(int clientNum,vec3_t at,vec3_t mins,vec3_t maxs,int *mode);
// An interior graph cell on the stand's level between lo and hi from it, nearest `near` (the camper's camping spot); 0 if none.
// Expected damage a second of a weapon mode at a target moving at `speed`, by the solved shot: the defenders' own
// choice (ChooseWeapon), shared with the flag carrier. 0 for modes whose hit chance was not measured.
struct bot2_aimSolution_s;
float Bot2_WeaponRate(int weapon,int mode,float speed,const struct bot2_aimSolution_s *sol);
// bot_aimRocketReach and bot_aimAirRocket for any shooter: whether a rocket is worth firing that far, and whether the target
// is in a high jump it can be shot out of.
int Bot2_RocketReach(const vec3_t from,const struct bot2_aimTarget_s *t,const struct bot2_aimSolution_s *sol);
int Bot2_AirShot(const struct bot2_aimTarget_s *t,int weapon,const struct bot2_aimSolution_s *sol);
// From `p` to the nearest live proximity mine of the bot's side, its own not counted; closer than the blast it is thrown when one goes off.
#define BOT2_MINE_BLAST 256.0f   // LT_SPLASH_RAD, g_weapon.c
float Bot2_TeamMineNear(const gentity_t *self,const vec3_t p);
// Where the team's base defender is, when it can energize this carrier now (bot_carrierMeetBase); 0 when it cannot.
int Bot2_EnergizerAt(int clientNum,vec3_t out);
// g_friendlyFire: the hull origins from which a teammate sets off the mines of the bot's side (its own not counted), for its routes.
int Bot2_TeamMineBox(int clientNum,vec3_t mins,vec3_t maxs);
int Bot2_MineBox(int clientNum,vec3_t mins,vec3_t maxs);
// The same round the enemy's, for a chaser that has seen them, while the carrier it is after is not among them.
int Bot2_FoeMineBox(int clientNum,vec3_t mins,vec3_t maxs);
// g_friendlyFire: a teammate (or the bot itself) is bringing the enemy flag in to a stand its own team's mines are round. Bot2_CaptureMined:
// how many mines, 0 when no capture is coming within `near` of the stand. Bot2_MinesLure: a living enemy is nearer to those mines than the
// carrier and about to set them off, so they are left for it. Bot2_ShootMines: the aim at one of them with the gun it has, from outside
// its blast (OpenJK's own code cuts a mine that is shot to a third, others' do not); 1 with `view`, `weapon`, `mode` set, *fire when the view is on it.
int Bot2_CaptureMined(const gentity_t *self,float near,gentity_t **carrier,vec3_t stand);
int Bot2_MinesLure(const gentity_t *self,const gentity_t *carrier,const vec3_t stand);
// Whether an enemy it knows of could be at the own flag before the carrier: the mines stay up then.
int Bot2_CaptureRaced(const gentity_t *self,const gentity_t *carrier,const vec3_t stand);
// Whether the team's base defender is there to take the flag of a carrier that dies in the mines: alive, near, nobody on it.
int Bot2_CaptureBaseFree(const gentity_t *carrier,const vec3_t stand);
int Bot2_ShootMines(gentity_t *self,vec3_t view,int *weapon,int *mode,int *fire);
// g_friendlyFire: whether a shot along `view` (NULL: as solved) would cost a teammate too much for what it does to `foe`: the first thing it
// hits is one, or its burst hurts one more than half as much as the foe, kills one, or reaches the one with the flag.
int Bot2_TeamHold(const gentity_t *self,const gentity_t *foe,const vec3_t eye,int weapon,int mode,const struct bot2_aimSolution_s *sol,const float *view);
int Bot2_CampSpot(const vec3_t stand,float lo,float hi,const vec3_t near,vec3_t out);
// The defender's command for this game frame. Idle until released.
void Bot2_DefenderCommand(int clientNum, int time, usercmd_t *cmd);
// Declared setup, from the corner start: the defender to its post, Force full.
void Bot2_DefenderRelease(void);
int  Bot2_DefenderAimExact(int client);   // bot_<role>AimExact
// The offense roles of a team (bot_offenseTwoRunners): 0 by the
// bot's name, 1 runs, 2 camps; the frame step that hands them out.
int Bot2_OffenseRole(int clientNum);
void Bot2_OffenseFrame(void);
// The CTF position a Bot2 bot plays: 1 base, 2 chase, 3 offense, 0 none known.
int Bot2_CtfPosition(int clientNum);
// The base defender keeps its Force instead of buying Speed (bot_baseKeepForce).
int Bot2_DefenderSavesForce(int clientNum);
// The settled rule groups shared with the runner (bot2_defender.c).
int Bot2_KeepMoving(void);
int Bot2_ItemErrands(void);
int Bot2_BesideItem(int client,int item,int beside,int gap);
// Whether a declared defender runs the movement searches (hops, strafes) now:
// always, unless bot_defenderWalkErrands keeps them to its chases.
qboolean Bot2_DefenderHops(int clientNum);

#endif
