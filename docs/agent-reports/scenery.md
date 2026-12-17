# Scenery report (ground agent: scenery.cpp + tools/scenerytest.cpp)

The work was split three ways partway through (see `src/geometry/scenery_parts.h`). This agent owns
`src/geometry/scenery.cpp`, `tools/scenerytest.cpp` and the `[scenery]` ground keys. Trees
(`scenery_trees.cpp`) and props (`scenery_props.cpp`: lamps, lights, playground, benches, garages, mounds)
belong to the other two agents.

## scenery.cpp
- **ComputeSite / SiteBlocked.**
  - Footprints are the world AABBs of the block-local rects from `BlockInfo.xf`. Block-local x runs −L/2..L/2 (the code in block_gen.cpp), not 0..L as the brief said.
  - The courtyard is `courtyard_size`, centred between the blocks. `courtyard_center` can override the centre.
  - Verges are 3 m strips along both long facades.
  - Paths cover:
    - each entrance footpath
    - a 6 m drive lane in front of each courtyard facade
    - the `keep_clear` camera corridors
  - Entrance positions use block-local (ex, 0, 0.08).
  - `SiteBlocked` tests footprints and paths, grown by the margin.
- **Ground.**
  - One height-field grid over the courtyard plus a 30 m packed-earth margin. The shot cameras at z ≈ −84..−90 stand on that margin.
  - Cells are 1 m within 15 m of every footprint and around the playground, and 6 m elsewhere. Grid lines always pass through footprint, verge, playground and asphalt edges.
  - No cells inside footprints.
  - Height: ±2 cm value noise, 40 sunken patches 2.5–4.5 cm deep and drain dips, all faded out within 1.5 m of the walls.
  - Verges are MAT_DIRT raised 7 cm. The playground patch and the outer margin are MAT_DIRT at asphalt height, so those borders are watertight.
  - Per-vertex normals, with tangents orthogonal to the normal.
- **Curbs.**
  - MAT_CONCRETE stones of about 1 m, 14 cm high, along the verge edges of both long sides, with returns to the wall.
  - Gaps are left at the paths and filled with a low dropped curb.
  - About 11% of stones are broken: tipped and sunk, or cracked in two.
- **Footpaths.**
  - Cracked precast slabs from the steps (z −2) across the verge and 1.6 m onto the asphalt.
  - About 35% of slabs are cracked into two settled pieces.
- **Drains.** 3 sunken rusty grates: a frame, 6 bars and a dark pit floor, each in a 6 cm dip.
- **Other.**
  - The `block_center` marker is at (0, 13.2, 0) with normal −Z.
  - VF_NO_SNOW is set on stone bottoms.
  - An extra.x = pos.y post-pass runs over every vertex BuildScenery appends.
  - BuildScenery calls ComputeSite → ground → BuildTrees → BuildProps, resetting the builder state between them.

## Counts (full scenery, current tree/props files)
| Part | Count |
|---|---|
| Ground | 26,114 vertices, 33,132 triangles |
| Curb stones | 271 (30 broken) |
| Path slabs | 21 (6 cracked) |
| Drains | 3 |
| Scenery total | 219,603 vertices, 139,884 triangles |
| Trees | 77,567 triangles |
| Whole scene | 657,920 vertices, 443,058 triangles |

The whole-scene AO bake takes 0.9 s. Mean ground AO is 0.92.

The lamps come from the props agent: 4 lamps, colour (1, 0.5, 0.15), range 22, **intensity 60**. Exactly one is on flicker channel 1, the lamp at (−26.8, 7.7, −24) by the playground.

## Validation
- **`build-scenery\scenerytest.exe`**
  - Every check on my output passes: unit normals and tangents, tangent ⟂ normal, winding against every vertex normal, indices, no degenerate triangles or NaNs, extra.x, ground extent, markers, lamps and flicker channel 1.
  - **One failure belongs to the trees agent:** `inside_footprint`, 668 MAT_BARK vertices inside block.main. One example is at (20.8, 14.4, 11.9): branches cross the main block's back facade.
- **`build-scenery\geomtest.exe`** (full BuildScene): all checks passed, no warnings, 0 hard failures.
- **Preview** (`build-scenery/scenery_top.bmp`, with a PNG copy):
  - Both blocks show their verges, curbs, entrance steps and slab paths.
  - The playground dirt patch sits at (−14, −26). Lamp glow rings show, with the flicker lamp in magenta.
  - Trees are along the verges and in the courtyard.
  - The garage row is near z −70, and the dirt margin surrounds the asphalt.

## Config keys added or changed in [scenery]
- **Changed:** `courtyard_size` is now 160, 230 (it was 140, 160).
- **Added:**
  - ground: `ground_margin`, `ground_fine_cell`, `ground_coarse_cell`, `ground_seed`
  - verges and paths: `verge_width`, `curb_height`, `path_width`
  - details: `sunken_patches`, `drains`, `playground_size`
  - camera corridors: `keep_clear`, as rectangles for the facade-climb, hero-window, stairwell, establishing and retreat shots

## Issues
- Tree branches enter the main block. The trees agent should repel or clip branches at footprints; the trunks themselves are clear.
- The verge step (7 cm) is hidden by curbs only. A missing curb stone would expose it, so broken stones are tilted or cracked, never removed.
- Footprints are AABBs, which is exact only for blocks rotated by 0/90/180/270°.

## Ingenuity

- **Reuse:** `ComputeSite` and `SiteBlocked` give every placer one answer to "is this spot free": building footprints, verges, footpaths, drive lanes and the `keep_clear` camera corridors. Trees, props and the street all place through it, and a future physics or spawning system should too, rather than keep its own list of no-go zones.
- **Shortcut:** footprints are axis-aligned boxes. That is exact only for blocks rotated by 0, 90, 180 or 270°, and breaks for any other angle. The 7 cm verge step is hidden only by curbs, so broken stones are tipped or cracked, never removed. A missing stone would expose the step.
- **How did they:** the ground is watertight without stitching. Grid lines are forced through every footprint, verge, playground and asphalt edge, with 1 m cells within 15 m of buildings and 6 m elsewhere, so the 26,114-vertex ground meets every curb exactly. `scenerytest` checks winding, normals, tangents and extents over all of it.
