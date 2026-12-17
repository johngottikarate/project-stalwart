# Geometry track report (block generator + BuildScene assembly)

The scope was split partway through. Scenery (`scenery.*`), AO (`ao_bake.*`) and `tools/geomtest.cpp` now
belong to other agents. This track delivers the block generator, the mesh builder and the `sw::BuildScene`
assembly. I had started a scenery file before the split; I deleted it (`scenery_gen.*`) and did not write
`ao_bake.cpp` or `geomtest.cpp`.

## Files (all new)
| File | Contents |
|---|---|
| `src/geometry/geo_util.h` | `V3` maths, Rodrigues rotation, splitmix hashing (`Hash01`), `Rng` |
| `src/geometry/mesh_builder.h/.cpp` | `MeshBuilder`: emission state (material, flags, seed, `PanelMap`, uv origin/offset, `maxCell`, `countBounds`), `Rect` (axis-aligned, with holes), `Box`, `OBox`, `Face` (planar tensor grid with holes, subdivided to `maxCell`, shared vertices within a face), `Quad`, `Tube` (closed tapered polyline tube with joint rings and parallel transport), `Pole`, low-level `Emit/EmitUV/Tri`; `Xform` (rotation about +Y and a translation) |
| `src/geometry/block_gen.h/.cpp` | `BlockInfo BuildBlock(cfg, section, isMain, builder, scene)` |
| `src/geometry/scene_build.cpp` | `sw::BuildScene`: builds the blocks (`block.main` first), then `BuildScenery`, then bounds from the builder, then `BakeAmbientVisibility` with `rays = [weather] ao_rays` and `maxDistance = [weather] ao_distance` (default 8). Prints counts and timings to stdout. |

Interfaces other agents use are stable: `BlockInfo {name, xf, length, depth, roofY, parapetTopY, entranceX}`
(entranceX holds the local x of each stair bay centre) and `MeshBuilder` as in its header.

## What the block generator builds
- **Frame.** The long axis is local X, centred on the origin. The courtyard facade sits at z=0 facing -Z and the back facade at z=depth. `facing_degrees` rotates about +Y (180 makes the courtyard facade face +Z).
- **Walls.** Each wall is described by (u right as seen from outside, v height, d depth behind the facade). All four walls go through the same code.
- **Panels.** Each bay x floor is its own panel. The face is inset by seam_width/2 on every side and has 1.5 cm edge returns. MAT_SEALANT strips sit 15 mm behind the face: vertical strips at bay lines, horizontal strips at floor lines.
- **Window panel.**
  - Opening 1.5 x 1.45 m, sill 0.85 m above the floor.
  - Reveals 0.22 m deep (MAT_PANEL; the top face has VF_NO_SNOW).
  - Protruding concrete drip sill.
  - Painted wooden frame (MAT_FRAME): outer frame, a centre mullion, two equal sashes. A top-hung fortochka sits proud on one sash, chosen per window.
  - Glass (MAT_GLASS) panes.
- **Loggia bay** (pattern 1). Panel face with the opening, so the slab edge shows as a 0.22 m band under the next floor's parapet. Inside:
  - 1.0 m parapet with its top, back face, floor slab, soffit and side fins.
  - Back wall with a balcony door (solid lower leaf, glazed upper part) and a window, each with 0.12 m reveals and joinery.
  - All interior surfaces get VF_LOGGIA.
  - With glazed_loggia_chance, a residents' enclosure: wood or rusty steel frames, 3-5 sashes, an optional transom, glass set at a random depth, sometimes a plywood pane.
  - Open loggias sometimes get a rusty drying rack, a down pipe or a crate.
- **Stair tower** (courtyard side, stair_bay).
  - Protrudes 0.3 m (MAT_CONCRETE) up to the parapet top, with a rusty flashing cap.
  - Stairwell windows sit 0.9 m above each half landing, so they straddle the floor lines. Each has a cross frame, VF_STAIRWELL glass and the odd boarded pane.
  - Entrance: door recess 0.4 m deep with a two-leaf steel door, a landing plus 2 steps (3 risers of 0.15 m), and a concrete canopy slab with an emissive bulb.
  - Lights: a warm entrance PointLight (1.0, 0.62, 0.30), range 7. Two cold tube lights (0.72, 1.0, 0.82), range 4.5, on random landings. In each block, the first tube of the flicker section uses flickerChannel 0 (on the main block that is the hero section, section 2, lowest landing, near `entrance_2`). All others use -1.
- **Plinth.** 4 cm proud band with a top ledge and basement vents. Vents are recessed and end in a rusty grille, a dark hole or a board.
- **Roof.** MAT_ROOF surface inset 0.25 m. A parapet panel row with seams, an inner parapet face and a rusty coping. Per section: an elevator machine room with flashing and a door, 2-3 vent stacks with caps, a drain, and 0-2 bent TV antennas (at least 3 per block).
- **End walls.** Blank panel grids.

## Attributes (coordinator notes applied)
- **Facade faces.** Outer panel faces, reveals, sills, loggia parapet tops and stair tower fronts carry VF_FACADE with panelPos, panelSize and windowRect. extra.y is the recess depth (clamped to 0 or more).
- **Glass and frames.** These carry the same panelPos, panelSize and windowRect values as their panel, without VF_FACADE.
  - For a loggia's back window and door, windowRect is that back window, so the interior room lines up.
  - Enclosure glass uses the loggia opening as its rect.
  - Glass T = right along the facade as seen from outside, B = world up, N points out of the building.
- **Height.** extra.x = world y on every vertex.
- **Flat seeds.** One seed per flat, where a flat is bays (0,1), (2,3), (4,5) of a section on one floor. The lit and curtain flags are also per flat. The hero flat is never lit. Only the hero bay's panes get VF_HERO.
- **Panel uv.** uv is in metres from the panel's bottom-left plus a random 0-4 m offset per panel, so it is continuous across one panel.
- **Tangent frames.** Horizontal faces use T=+X, B=+Z (block-local, rotated with the block).

## Counts, timing and validation
Measured with a scratch harness, `build-geometry/scratch/blocktest.cpp`. It compiles `block_gen`, `mesh_builder` and `config` directly, because scenery and AO were not on disk yet.

- **Blocks only:** 438,317 vertices and 303,174 triangles, generated in 0.06 s. Per material: panel 131k v, concrete 33k, sealant 19k, glass 19k, frame 206k, rust 28k, roof 1.7k, lamp 112.
  - That leaves about 1.06 M vertices of the 1.5 M budget for scenery.
  - Frames are the largest group. Joinery bars use a 1.6 m cell, because AO along thin bars doesn't matter.
- **Lights:** 21 (main 4 x 3, far 3 x 3).
- **Markers:** `entrance_0..3`, `hero_window` at (10.50, 19.58, 0.16) with normal -Z, and `far_block_center`. The scenery agent adds `block_center` and `playground`, so the block generator does not.
- **Validation:** 0 failures over every vertex and triangle:
  - unit normals
  - winding: dot(cross(b-a, c-a), n) > 0 for all three vertices
  - tangent unit length and perpendicular to the normal; bitangent perpendicular to the normal
  - no NaNs
  - indices in range
  - VF_FACADE vertices have panelSize > 0
  - no degenerate triangles
- **Compiler:** `stalwart_core` builds with /W4 and no warnings in `build-geometry`.
- **AO bake time and full-scene counts are not measured.** `ao_bake.cpp` and `scenery.cpp` were not on disk when I finished, so `BuildScene` could not link into an executable. `geomtest` (test agent) should report them.

## Roof heights (for the weathering grime band)
| Block | Roof surface | Parapet top | Coping top |
|---|---|---|---|
| main | y = 26.40 | 27.30 | 27.335 |
| far | y = 34.80 | 35.70 | 35.735 |

The far block spans world z = 83..95 (facing 180, origin z = 95). The main block spans z = 0..12, and its stair towers and steps reach z = -2.0. A split at z = 47.5 works.

## Preview
The harness writes orthographic front and detail elevations plus perspective entrance and roof views as PNGs in `build-geometry/scratch/`. I checked them with Read:
- The seam grid reads clearly, with the uv offset varying per panel.
- Every window panel has a central window with a fortochka on one sash.
- Loggias show the slab edge band, a back door and window, glazed enclosures with a mismatched plywood pane, and drying racks.
- Stairwell glazing is offset half a floor.
- Entrances have a canopy, a bulb, steps and a two-leaf door. The plinth vents show.
- The roof has machine rooms, vent stacks and antennas.
- The hero window sits at section 2, floor 6, bay 3.

## Config changes (my sections only)
- `[block.main] hero_window = 2, 6, 3`. It was `2, 6, 4`, but bay 4 is a loggia, which buried the hero window 1.2 m deep. Indices are 0-based. Loggia hero windows still work: the marker goes on the back window.
- New keys `entrance_light_intensity` and `stair_light_intensity` in each `[block.*]` section (main 2.5 / 0.9, far 2.0 / 0.7).
- `[weather] ao_distance` (optional, default 8) is read in BuildScene.
- I added no `[scenery]` keys.

## Known issues
- Plain T-junctions where faces with different subdivisions meet at right angles. There are no T-junctions inside a coplanar face, because the tensor grid is shared.
- There is a 1-2 mm notch at building corners where the panel insets meet.
- The open fortochka (tilted vent) is not modelled; every vent is closed.
- Stairwell tube lights sit 0.25 m behind the facade plane. Point lights are unshadowed, so they can light the stair tower reveals from inside, which is intended.
- **Build type.** A fresh `cmake -B build-geometry` configured as **Debug** (/Od /RTC1), probably because of an environment variable. I set `-DCMAKE_BUILD_TYPE=RelWithDebInfo` explicitly. The AO bake will be far over budget in Debug, so other build dirs should check this.

## Contract requests
None needed. Suggestion only: an optional `const char*` debug name per light (or a parallel marker for each light) would help the Director target stairwell tubes. For now, lamps are exposed by the scenery agent's markers, if it adds them.

## Ingenuity

- **Reuse:** `MeshBuilder` (`Face` tensor grids with holes, `Tube`, `OBox`, `Rect`) is the toolkit every geometry track builds with. `BlockInfo` gives other tracks each block's transform, roof heights and `entranceX`. One `Vertex.seed` per flat lets shading and the interior agree on which windows belong to one home. Each bay × floor is its own panel with sealant joints: that is the record of how the building was assembled, which the physics track needs for HANDOFF's "the building comes apart the way it was built".
- **Shortcut:** joinery bars use a coarse 1.6 m cell because ambient occlusion along thin bars barely changes. Avoided: T-junctions inside a coplanar face, because the tensor grid shares vertices across the whole face. Where it breaks: faces with different subdivisions still meet in plain T-junctions at right angles, and the panel insets leave a 1–2 mm notch at building corners.
- **How did they:** two nine-storey blocks, 438,317 vertices and 303,174 triangles with panels, joinery, loggias and roofs, generate in 0.06 s. A validation pass over every vertex and triangle (unit normals, winding, tangent frames, NaNs, index range, degenerate triangles) finds 0 failures.
