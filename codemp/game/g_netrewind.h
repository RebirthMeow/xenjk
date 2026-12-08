// g_netrewind.h -- lag compensation with the exact pose (g_netrewind.c, NET-132). Hooks: G_NetRewindInit in
// G_InitGame, G_NetRewindFrame at the end of G_RunFrame, G_RewindTrace in place of trap->Trace at hitscan sites.
#pragma once
void G_NetRewindInit( void );
void G_NetRewindFrame( void );
// trap->Trace, judged against where the shooter saw the other players when g_netRewind asks for it
void G_RewindTrace( gentity_t *shooter, trace_t *results, const vec3_t start, const vec3_t mins, const vec3_t maxs,
	const vec3_t end, int passEntityNum, int contentmask, int g2TraceFlags, int useLod );
