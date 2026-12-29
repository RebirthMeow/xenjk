# Chasers drop down to the lower route (2026-12-22)

In the chase7 clip Lune does not jump down to intercept the flag carrier, and her goal is the other side of the map.

**Causes, 0:14 to 0:26.** The pull at 0:13.6 hit (Judy's velocity went from about 500 u/s away from Lune to 410 toward her), but the lead run
already had Lune's back to her. Judy then took the lower route. Kejim's top route is 440 u above it, over the graph's
drop limit of 400, so the only way down was 12-14 s round and the point below was refused; the fallback is the enemy stand.
In the air she had no graph cell, the route check was skipped, and the point below was taken until she landed again.

**Changes** (cvars default to off; the third needs `bot_chaserInterceptPath`):
- `bot_graphDropReach 480`: drops of 400 to 480 u are added at map load, from a cached graph too (138 on Kejim). Takeoff at the true ledge:
  from a cell's centre there was no run-up (49 of 226 tries with nothing to try, then 9 of 187). Landing aimed 144 u out:
  at run speed she came down 450-700 u out, off her route. Two failures switch a drop off for a while, not for good.
- `bot_chaserPullClose 2000` (already there, was 0): after a pull that hit, go for the carrier for 2 s.
- The route check uses the cell below her in the air.

**Check**, 4 two-minute worlds (`pf`) against 8 before (`pa`, `pc`), so compare per world:
- Goal changes between the point below and the far stand within 0.7 s: 7 in 4 worlds, 206 in 8.
- Chaser drops landed from the top to the lower route: 9 in 4 worlds, 2 in 8, 10 to 12 health each.
- Chaser drop searches that ended in a plan: 9% first build (`pd`), 6% with the ledge takeoff (`pe`), 28% with the nearer landing (`pf`).
  Most plans that did not end in a drop were called off at the ledge.
- Chaser falls: 1 in 4 worlds; no drop plan was running then (`pf-4`, 0:22, walked off after a flag return). Captures were not compared.

**Clip chase8_lune** (`match.py`, one match): 0:43-0:44 six drop searches at one ledge fail and she goes on along the top; 0:50 she drops,
lands at 0:51.4 for 10 health, pulls Judy back at 0:51.9 and follows her for 2 s without a shot; Judy gets away. 0:58.2-1:00.4 she waits
at an intercept point with Judy 3,000 u away.

All bots may use the drops, runners too.
