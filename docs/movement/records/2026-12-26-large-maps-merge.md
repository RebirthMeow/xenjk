# Large maps and free-for-all on the bot baseline (2026-12-26)

The large-map and free-for-all bots are merged into the baseline, so there is one bot version (graph storage per map,
`bot_graphMaxCells`, walk stall, steep bail, bounded
guide, `addffa`, `bot_ffaLoadout`).

Choices where both sides had changed the same thing:

- **A steep floor.** The baseline walks to the route's next square; the large-map bail walks at the point looked ahead to, which past a steep
  face may be a pit. The baseline's remedy goes first, the bail runs where it has none.
- **The fall stop** (`bot_moveRolloutFallStop`) measures each hop from the floor it left, as `bot_moveFallLeg` does.
- **A carrier's way out** has to be reachable by route from where it is, and is then planned with its Speed as before.
- **A camp spot search** that found nothing waits a second, in every place that asks.
- The room tables are sized per map like the other per-cell arrays.

Four 10-minute matches a map (`merge59-kejim`, `merge59-ctf4`, `merge59-dant`), per 20 minutes, before (`kejim58b`, `base198-ctf4`,
`dant58`) and merged:

| | Kejim | ctf4 | Dantooine |
|---|---|---|---|
| captures | 15.5, 17.5 | 8, 12 | 17.5, 19.5 |
| kills | 235, 232 | 165.5, 160.5 | 235, 245 |
| falls by own move | 2, 3 | 0.5, 0.5 | 3, 0.5 |
| standing still, s | 11.5, 5 | 234, 220 | 26, 10 |
| path refused, s | 4.5, 7.6 | 7, 2 | 7, 0 |
| a flag lay dropped, s | 30.5, 74 | 65, 47 | 86, 51.5 |

No crash or error; no difference is past chance except the seconds a golan shot is held on Kejim (139 to 84, better). The walk stall and the
steep bail never ran in the twelve matches: the baseline's remedies come before them. The bail ran four times for the older reason
(`floor_startsolid`), with one teammate on another's head by Kejim's ramp: 7.5 s, the one long stand. Open: a bot hanging on a body, in the
air with no speed and no route, waits for the other to move.

Free-for-all on Beauclair (`w3_city`), four hunters, 3 minutes, one world each side by side: the version before 5 frags, the merged one 8;
no crash or error, all 781,957 cells in one graph. One world each says it works, not which is better.

The hunters' fixture was older than the consolidation and set none of the baseline's movement rules. It sets them now, without the two that
look over the whole map at load (`bot_moveMapWays`, `bot_movePlanRoom`). Five minutes each, same DLL: 12 frags without them, 18 with; `held_still`
lines 71 and 49; no crash or error. The aim settings are left as they were. A graph cached by the older DLL is not reused (the
name now carries gravity and speed): the first launch builds it again, about half a minute.
