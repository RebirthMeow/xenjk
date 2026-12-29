# Pistol past saber range: `bot_defenderPistolFar` (2026-12-22)

Once an enemy is out of saber range a defender should switch to the pistol. In a base defender clip it did not: after its saber fight
at the stand (0:12) Wesker followed the carrier for 4 s, 250 to 650 u behind, with the saber out. It had no loadout gun, and
`PistolOk` refused the pistol at anyone holding a lit saber, at any distance, so it kept selecting a repeater it did not own.

`bot_defenderPistolFar R` (default 0; 200 used): past R units the pistol comes out whatever the target holds; the saber is
back within 3/4 R. A saber blocks only from in front (`WP_SaberCanBlock`), so the charged shot waits while the target faces
the shooter with its saber lit, and goes once it looks away. Base, chaser and camper.

Ticks where one of them has no gun, and sees a saber holder 200 to 1,500 u away (`pf.py`, two-minute Kejim worlds):

| | worlds | saber in hand | pistol in hand | shots |
|---|---|---|---|---|
| before (qe, qh) | 6 | 58% | 42%, mostly while asking for a gun it lacked | 8 |
| after (qi) | 4 | 0% | 100% | 45 |
