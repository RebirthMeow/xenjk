# Hair chains from a source game's bone dynamics (Bonamik)

FF7 Rebirth ships each character's hair dynamics as a Bonamik asset (BNM): bodies on bones, cones, links and
collision shapes. `tools/hair/build_bonamik_chains.py` moves that authored set into a converted Ghoul2 model's bind
space and writes the HCH1 sidecar ([FORMAT.md](FORMAT.md)). Nothing is tuned: the particles, cones and links are the
asset's own (the "Route A" reading the engine's solver implements, [README.md](README.md)). Models without source
dynamics use the generic path instead ([PRESETS.md](PRESETS.md)).

## Inputs

The sidecar and every input are derived from private source data. They stay with that data and ship only in the
model's own pack.

- **A per-character `char.json`:** paths and options. The tool's docstring lists the keys.
- **The skinned source glTF the GLM was converted from.** Its skeleton carries the dynamics bones.
- **A JSON property dump holding the BNM.**
- **The converted GLM and the GLA.**

```bash
python tools/hair/build_bonamik_chains.py char.json --glm model.glm --gla _humanoid.gla --out model.chains --report report.json
```

## How the spaces meet

The converter re-poses each body region onto the target skeleton, so no single transform maps source to GLM.

1. **Pairing.** Vertices are paired by texture coordinate, using only coordinates that occur once on each side.
2. **Per-bone fit.** A similarity transform is fitted for each source bone to the pairs it dominates.
   - The host (the head) fits over its whole subtree. Face and hair are rigid with the skull at bind, and the fit is
     exact (residual about 1e-6 units).
   - A bone with too few pairs pools the unfitted helper bones below it, as long as they still fit as one rigid piece.
   - Failing that, it borrows its nearest fitted ancestor's fit.
3. **Chain bones.** Hair bones take the host's fit. A garment chain's bones take the fit of the bone its root hangs
   from (see Garments). Binds keep the rotation only, because the engine requires rigid binds.
4. **Colliders.** Each collision shape takes its own bone's fit and rides the game bone that most of those pairs are
   skinned to.
5. **Render entries.** Every source vertex is placed by its region's fit: the host's for head and hair, otherwise its
   dominant bone's own fit (or the nearest fitted ancestor's). Each GLM vertex at every LOD is then matched.
   - A source vertex with the same texture coordinate within 1.5 cm is the same vertex. The converter blends regions
     at joints, which moves a belt or waistband vertex by up to about a centimetre.
   - Otherwise the nearest source vertex counts only if it is exact (0.02 cm). At a decimated LOD it may also be up to
     1.5 cm off, but only when the converter skinned the GLM vertex to the chain's host game bone. That keeps skin
     near a chain off the chain.
   - The report's LOD 0 `coverage` counts, per group, the chained source vertices some GLM vertex matched
     (coincident duplicates once). Source vertices that share a texture coordinate with another can show as missed
     when their GLM vertex took the twin.

## Garments

Groups that hang from the body (trousers, belts, skirts, bows) are simulated when `char.json` lists them in
`body_groups`.

- **Hosts.** Each chain root hangs from the nearest ancestor that is no dynamics helper (`_Phy`, `_Spo`, `Kdi`,
  `_End`): Cloud's trouser panels from the thighs and shins, Welcome Dance's skirt from the hips. That bone's fit
  places the chain, and its voted game bone hosts it through the bone-host table (flag 4). Bones below a root take
  the root's host. A host without a fit of its own stops the build.
- **Body physics.** Garment particles carry the body bit (12) with body group 0, as the 2026-10 Tifa skirt did, so
  `r_hairSprings`, `r_hairSpringLimit` and `r_hairSpringOther` tune them and hair settings do not.
- **Palette.** GLA bones plus chain bones must fit in 256. The report's `bones_by_group` gives each group's cost. List
  `body_groups` in priority order and drop from the end until the build fits; the rest stay rigid.
- **Layered garments.** A garment whose roots hang in the skeleton from another garment's simulated bones (Welcome
  Dance's outer skirt below the skirt) is better left out of `body_groups`. Its weighted bones then ride the solved
  layer below rigidly. Simulating it would pin its roots to the hips, since anchors follow their host, not the
  solved layer, and the layers would come apart.
- **Authored overlap.** Some garments start inside their colliders at bind (Welcome Dance's skirt is up to 7 cm inside
  the hip capsule). Chain and collider share the same fit, so the source has the same overlap and its solver pushes
  the cloth out the same way.

## Rules

- **Groups.** By default every group whose chains all hang from the host is simulated: hair and head accessories.
  Other groups (garments, belts) stay rigid unless listed in `body_groups`.
- **Coneless roots are pinned.** A dynamic body that is no cone's child (such as Cloud's `C_HairFQ_a`, `L_HairG_a`)
  becomes a kinematic anchor. The engine only moves bones through cones, and a free particle with no cone flings.
- **Rigid-follow records (`mKDIs`) are reported, not ported.** Anchors are animated, not simulated.
- **Links from a particle to a kinematic body are reported, not ported.** HCH1 links join particles only. Cloud has
  one, a soft tether from `L_HairA_c` to the skull (stretch 0.2).
- **Some shapes are skipped.**
  - Planes, as the Route-A reading does.
  - Colliders on bones the source simulates. They would be left in place while the hair moves.
  - Colliders on kinematic-graph helpers with no skinned bone above them (Welcome Dance's arm and upper-body limit
    shapes): they have no fit.
- **Containment.** `bIsInverse` shapes get the containment flag.
- **Collider offsets.** These are Unreal bone-local centimetres. An offset `(x, y, z)` is glTF `(x, z, -y)`. This was
  checked against the 2026-10 Tifa sidecar, where collider points agree to about 0.1 units.
- **Gravity.** It points down the GLM's -Z. The host's fit carries the converter's head tilt, so it is not used here.
- **Collision iterations.** `collision_iterations: 4` in `char.json` is the FF7R convert default.
- **Mirrors.** These are bones the source drives from a neighbour through its kinematic graph, listed by hand as
  `mirrors`. The report's `rigid_weighted_phy_bones` lists skinned dynamics bones that nothing drives. An empty list
  means no mirrors are needed.

## Checks

- **Offline motion:** `tools/hair/hc_motion_check.py model.chains --dll hc_eval.dll` runs the engine's own solver
  (built as in [PRESETS.md](PRESETS.md)) with the game's feel and flow defaults. It covers rest, run and stop, turns,
  a jump and a head nod, and reports offset from the animated pose, segment stretch and non-finite states. The nod
  moves only head-hosted chains, and no scenario moves a limb, so garment poke-through is an in-game check.
- **In game:** record a hair dump (`r_hairDump`), convert it with `hcd_to_hcr.py` and replay it with `hc_replay`. The
  one-step and free-run differences should be 0.
