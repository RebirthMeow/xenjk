// Spots for the defenders from the flags and the route map, for any map (bot2_spots.c).
#ifndef BOT2_SPOTS_H
#define BOT2_SPOTS_H
enum {SPOTS_MINES,SPOTS_GUARD,SPOTS_OUTER,SPOTS_AMBUSH,SPOTS_KINDS};   // by the flag; the base's posts; the chaser's post; the chaser's ambushes
#define SPOTS_MAX 8
// Up to max spots of `kind` for the flag of `team`; how many. Worked out on the first call of a map.
int Bot2_AutoSpots(int team,int kind,vec3_t *out,int max);
#endif
