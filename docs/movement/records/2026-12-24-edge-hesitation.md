# Standing at edges (2026-12-24)

Clip judy_20 shows a carrier hesitating at corners and edges. A stop here: a runner or camper on the way to the flag or home,
more than 350 u from both stands, on the ground under 60 u/s for 0.2 s or more. Set iy (4 matches of 8 min): 58 stops, 29 s, 25 s of them with no keys. The walk
brakes to a stand at the takeoff of its route's next jump or drop, and the jump is not there yet:

1. `Move_HoldSearch`: a carrier that aims (`CarrierFight`) or turns to block (`CarrierBlock`) puts the search for its next hop off, every frame. At a takeoff
   it stood there until it stopped aiming: 0.6 s with the enemy 32 u away, 2 s while blocking.
2. Jumps tried from a standstill: of the golan jumps 2 of 62 were found so, of all others 37 of 196. Each failure led to the one beside it: a camper
   tried them in turn by the red golan for 11 s.

- `bot_carrierEdgeFirst 160` (default 0): within 160 u of a jump or drop still to be searched, the carrier neither aims nor turns to block. After a search that
  found nothing it aims until the next one, 250 ms on.
- `bot_moveStandSiblings 5000` (default 0): a jump or hop that finds nothing from under 100 u/s is avoided for 5 s, with up to 12 others within 96 u of its
  takeoff that go the same way.

| 4 matches each | stops | s |
|---|---|---|
| is, it, iu, iv, iw, ix, iy (without) | 46, 48, 51, 55, 29, 66, 58 | 47, 38, 30, 35, 14, 44, 29 |
| iz (with both) | 30 | 20, of which 7.2 one stop off the graph (below) |

Carriers fired more, not less (555 and 452 lines). Falls 37 (without: 26-41), attackers' deaths 230 (209-222): no gain there, and one set does not tell whether it is a loss.

Open: a bot that lands on a ledge with no graph cell and no cell within a short drop stands until the stranded kill: 10.4 s (iz-m2, runner at 1559,2760,1688) and
9.3 s (iw-m2), the only two in 16 matches.
