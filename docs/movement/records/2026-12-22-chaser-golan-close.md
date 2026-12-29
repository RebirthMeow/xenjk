# Chasers and their own golan splash (2026-12-22)

In the chase7 clip Lune lost most of her health to her own golan at 34 and 138 u. The defender layer only fires the golan's alt (two balls,
60 splash each within 128 u). Over 38 two-minute worlds, by distance, damage per chaser shot (enemy / self): 40-80 u 46/26,
80-120 u 38/18, 120-160 u 34/13, 160-200 u 30/6. The plain fire, no splash, did 11, 13 and 24 in the first three bands.

- First version, plain fire always within 150 u: no self damage, but about half the golan damage to enemies. Dropped.
- `bot_chaserGolanClose S` (default 0; 0.4 used): plain fire only when the alt's two blasts could cost more than S of the
  health and armor left, by the distance now or when the balls arrive.

Check: 8 worlds before (`p9`, `pa`): 1,219 self damage, 8 hits of 25 or more, 5 chasers killed by their own golan. 4 worlds with 0.4 (`pc`): 56, 0, 0.
Golan damage to enemies 165 a world against 364 before, with half as many golan shots (5 a world against 10); per shot 33
against 36. Few shots (20), so the per-shot figure is rough, and why there were fewer shots was not looked into.
The rocket's self damage (617 in 8 worlds) is not touched.
