# Campers standing still (2026-12-22)

Clip run5_reze: as camper Reze stood at one spot, 516 u from the blue stand, from 0:47 to 0:57.8. Two causes:
- Target choice. The defender layer picks the visible enemy nearest its own team's flag carrier. The red carrier was at the far base,
  so she watched enemies 1,600-6,000 u off and kept Yuffie, 460 u away and in sight, for only 0.7 s, less than the 0.8 s wait before firing.
- By design a camper walked to one spot and stood on it, in a fight too.

Changes, default 0:
- `bot_defenderTargetNear 1500` (all defender roles): a teammate with the flag further off than this is not the anchor; the bot's own position is.
- `bot_camperDrift 900`: within 600 u of the enemy stand, a camper steps to another camp spot about 200 u to its left or right by turns
  every 900 ms, on the same ring and ledge clearance as before.

Check, 4 two-minute worlds each (`ph` before, `pi` after): time standing still while camping 47% and 19%, longest 8-24 s and 1.6-6.2 s; target
over 1,500 u away 73% and 50% of the time; damage per camp second 2.2 and 2.8 (spread 1.2-2.9 and 2.5-3.4).
Falls of the four runner/camper bots 3 and 6: one of the six in the camper role, fighting about 1,000 u from the stand; the others were carrying or fetching the flag.

Also: `bot_moveLedgeIn` left out bots with a jump just ahead; one pulsed 0.5 s beside a jump in `pi-4`. It now covers them at 60 u/s or less.
Built after the four worlds; only the clip match has run with it.
