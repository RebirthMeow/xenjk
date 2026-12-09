// bg_netspread.h -- a fire's random draws, seeded so the shooter's client can repeat them (g_netSpreadSeed,
// g_netmissile.c; the drawing in cg_netmissile.c). Game and cgame both include it, so both make the same sequence.
#pragma once

// the seed of one fire: the firing command's time and the player's number
static QINLINE int BG_NetSpreadSeed( int cmdTime, int clientNum ) {
	return cmdTime * 31 + clientNum;
}

// the next draw, uniform in lo to hi, as Q_flrand( lo, hi ) is
static QINLINE float BG_NetSpread( int *seed, float lo, float hi ) {
	return lo + ( hi - lo ) * Q_random( seed );
}
