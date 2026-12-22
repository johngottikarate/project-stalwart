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
  - Entrance: door recess 0.4 m deep with a two-leaf steel door, a landing plus 2 steps (3 risers of 0.15 m), and a concrete canopy slab with an emissive bulb. The dimensions are the shared constants `geo::entrance::*` in `block_gen.h`.
  - The plinth band stops on the tower's side faces, so the doorway cuts through the plinth and the band's cut end is closed by the tower jamb (see "Door recess and plinth" below).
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

## Restart point

Door recess task done; branch `geometry/door-recess`, committed locally, not pushed. Next:
- The coordinator applies `[street] route_door_out = -0.03` (street track) and reruns `streettest` and `layoutcheck`.
- Captures are in `review/geometry/door_look/` (shared tree), made with `lookdiff.py` against `review/perf/variants/main24`. The staged variant is `review/perf/variants/door/`, which can be deleted once reviewed.
- Rebuild: `cmd //c "tools\\build.cmd build-door"`. Verify: `python -I tools/run_tests.py build-door` and `build-door/geomtest.exe --selftest --no-preview`.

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
- The plinth band meets each tower side face in a plain T-junction: the band's edge lies on the side face, so there are no shared vertices. It is closed, but not welded.
- The open fortochka (tilted vent) is not modelled; every vent is closed.
- Stairwell tube lights sit 0.25 m behind the facade plane. Point lights are unshadowed, so they can light the stair tower reveals from inside, which is intended.
- **Build type.** A fresh `cmake -B build-geometry` configured as **Debug** (/Od /RTC1), probably because of an environment variable. I set `-DCMAKE_BUILD_TYPE=RelWithDebInfo` explicitly. The AO bake will be far over budget in Debug, so other build dirs should check this.

## Door recess and plinth (2026-12-18, claude-2)

Task: the street report (section 6) says the plinth face crosses the entrance door recess up to 1.2 m.

**What I found.** That defect was already fixed on `main` by the coordinator in c0543fc ("open entrance doorways": the plinth band skips the tower bays). The street report was written before that fix. At fb74d29 streettest prints no recess warning, either with the default `route_door_out = 0.08` or with -0.05. Two problems were left, and I fixed both:
- **A see-through slit beside every tower.** The band's gaps ran from bay line to bay line (`u0..u0+W`), but the tower side faces stand half a seam (12.5 mm) inside the bay. Below the plinth top, nothing closed that 12.5 mm x 1.2 m strip: no band, no panel, no sealant. So beside all 14 tower jambs (7 entrances x 2) you could see into the void under the building. A ray probe found no surface at all behind it: 126 of 126 rays passed through.
- **Nothing kept the doorway open.** No test checked that the doorway stays clear, so a band put back across it would only show up as a street warning at one entrance.

**What changed.**
- `block_gen.cpp`, `LongWall`: tower gaps are now `[u0 + sw/2, u0 + W - sw/2]`. The band, and its top ledge, end exactly on the tower side planes, so the side face closes the cut end. Real panel blocks are built the same way (references below): the entrance floor sits a step above the pavement, below the 1.2 m plinth of the technical basement, so the stair-tower entrance interrupts the plinth and the plinth butts against the entrance jambs.
- `block_gen.h`: `geo::entrance::{kTowerOut, kHalfWidth, kSill, kHead, kLeafD}` are now the single source of the entrance dimensions. `StairTower` uses them, and its numbers are unchanged. New `geo::EntranceFrames(cfg)` gives the world-space frame of every entrance of every block from the config alone, with no mesh build: threshold centre, right and out vectors, opening, recess depth, jamb offset, plinth height, and whether the street track builds the porch.
- `tools/geomtest.cpp`: new checks over all frames:
  - `entrance_doorway`: no triangle (SAT triangle-box test) may cross the clear opening. The opening runs from the tower face to 6.5 cm in front of the leaf, which clears the handle, and stays 2 cm inside the reveals.
  - `entrance_jamb`: 18 rays per entrance, aimed +z at 2, 6 and 10 mm outside each tower side, at 0.7 m, 0.95 m and plinth - 0.05 m, must hit a surface before the facade plane.
  - `entrance_frame`: each `entrance_N` marker on the main block must sit within 2 cm of where its frame says.
  - The selftest builds a doorway by hand and plants three faults: a band across the doorway, a band that stops on the bay line, and a frame shifted 0.1 m. Each must raise its category.

**Proof on the real scene.**
| Build | geomtest entrances line |
|---|---|
| this branch | 7 doorways, 7 clear; 126 jamb rays, 126 closed by the plinth; 0 hard failures |
| fb74d29 gaps (`u0..u0+W`) | 126 jamb rays, **0** closed (`FAIL entrance_jamb 126`, first surface "none") |
| pre-c0543fc (no gaps) | 7 doorways, **0** clear (`FAIL entrance_doorway 7`: concrete at 0.26 m behind the tower face, up to 0.10 m above the sill, which is the old plinth face) |

Both probe runs were local reverts. They were rebuilt and restored, and are not committed. The mesh changes only at the 14 jamb strips. Blocks: 665,810 vertices and 481,086 triangles, which is +10 / +10 against fb74d29 because the shortened band runs subdivide again.

**Verification.**
- The build in `build-door` has 0 warnings.
- `run_tests.py build-door`: 18/18 pass (geomtest, aotest, scenetracktest, directortest, scenerytest, propstest, treetest, squaretest, streettest 84/0, layoutcheck pass, interiortest 261/0, meshcheck pass, lighttest, baketest, fogtest, padtest, albedotest, posttest).
- The geomtest selftest passes, including the 4 entrance cases.

**Captures** (`review/geometry/door_look/` in the shared tree). I ran `lookdiff.py` at 1600x900 with base `review/perf/variants/main24` and the variant `review/perf/variants/door`, which is this branch's exe and shaders.

| View | Max diff | Changed | >2 | What changed |
|---|---|---|---|---|
| street_porch | 71 | 4.48 % | 0.25 % | The doorway is unchanged and already open: the leaves reach the threshold on the landing in both images. Changes are ≤ 5 levels of bake noise around the landing, plus the plinth top-ledge line to the right of the tower, where the shortened band re-subdivides (per-vertex bake). The slits are hidden here behind the 0.3 m tower protrusion. |
| entrance_approach | 94 | 0.62 % | 0.05 % | **The slit is visible and now gone.** In the base, column x = 710 at the left jamb of entrance_2, from the plinth top (y 488) to the ground (y 556), shows a cold blue-grey line (RGB about 90/93/104) where you see through into the void under the building. The door image shows lit plinth concrete there (about 150/130/115). The same happens at x = 1590 (the next jamb). Crop: `entrance_approach/jamb_crop_x6.png` (base left, door right). |
| hero_closeup | 1 | 0.02 % | 0 | none |
| shot0_t7 | 34 | 0.12 % | 0.002 % | one pixel column at x = 949, y 635-640: a distant jamb slit closed |
| shot3_t5.5 | 1 | 0.0002 % | 0 | none |

**`[street] route_door_out` (street track; tested locally, not committed).**
| Value | Result |
|---|---|
| -0.05 (street report's suggestion) | streettest 84/0, but **layoutcheck FAIL**: `walk_street_to_entrance_2` is blocked at s = 88.79-88.93 m by 10 rust_metal triangles near (7.41, 1.07, 0.05). That is the door handle, 3.5-6 cm behind the facade plane. |
| -0.03, -0.02, 0.0 | streettest 84/0 and layoutcheck pass |

The recommended value is **-0.03**. The walk then ends 3 cm behind the facade plane, 0.5 cm in front of the handle and 7 cm in front of the leaf.

## Contract requests
- **Street track.** Apply `[street] route_door_out = -0.03` (not -0.05; see the table above). The stale defect comments in `tools/streettest.cpp` (`inRecess`, "plinth face crosses the recess") and `street_plan.cpp` (the walk end comment) can go. `street_plan.cpp` hardcodes `towerFront = 0.3` and the door plane at +0.05. `geo::EntranceFrames` / `geo::entrance::*` give the same numbers from the generator, and the leaf actually stands at +0.10.

Earlier note (still open): no other contract request was needed. Suggestion only: an optional `const char*` debug name per light (or a parallel marker for each light) would help the Director target stairwell tubes. For now, lamps are exposed by the scenery agent's markers, if it adds them.

## Ingenuity

- **Reuse:** `MeshBuilder` (`Face` tensor grids with holes, `Tube`, `OBox`, `Rect`) is the toolkit every geometry track builds with. `BlockInfo` gives each block's transform, roof heights and `entranceX`, and the new `geo::EntranceFrames(cfg)` gives every entrance of every block in world space (threshold, opening, recess, jambs) from the config alone. The street porch, director cameras, interior stairwell and physics walk-through can use it instead of hardcoding 0.3 m and +0.05. One `Vertex.seed` per flat, and one panel per bay × floor with sealant joints, record how the building was assembled, which physics needs for "the building comes apart the way it was built".
- **Shortcut:** avoided ending the plinth band on the bay grid line, the cheap choice that looked right from the hero camera but left a 12.5 mm see-through slit beside all 14 tower jambs; the band now ends on the tower side planes. Taken on purpose: the band meets the tower side in a plain T-junction (closed, not welded), and joinery bars use a coarse 1.6 m AO cell. It breaks if someone changes the tower protrusion or seam width without going through `geo::entrance` / `seam_width`; `geomtest` then fails loudly.
- **How did they:** two blocks, 1.24 M scene vertices, generate in about 1.5 s, and geomtest proves every doorway with numbers. The `entrance_doorway` and `entrance_jamb` tests pass 7/7 doorways and 126/126 jamb rays on this branch. The same rays found 0/126 closed on the fb74d29 gaps, and the doorway test found 0/7 clear on the pre-c0543fc plinth. The selftest plants all three faults on a hand-built doorway.

## References

Added afterwards by the research-scene agent (2026-12-17). The block was built without cited sources; these
are the references it was checked against. Findings are not fixes: the geometry track or the coordinator decides.

| Source | What it told us | Confidence |
|---|---|---|
| World Housing Encyclopedia, report 55, "Large reinforced concrete panel buildings (Series 122, 135 and 1-464c), Russia" (Klyachko, Mortchikchin, Nudga, CENDR): https://wheki-dev.globalquakemodel.org/reports/report_55 | Typical panel block is about 60 m long and 12 m deep (1-464c: 89 m x 11.5 m). Storey height 2.7 m for 1-464c and 2.8-3.2 m for series 122/135. Cross-wall spans 2.7-3.6 m. Windows are 10-15 % of the wall area. Precast room-size floor slabs, welded or grouted panel joints. | High: an engineering survey by named structural engineers, peer-reviewed. |
| Russian Wikipedia, series 1-464: https://ru.wikipedia.org/wiki/1-464 | Exterior panels are "narrow-step", 2.6 m and 3.2 m wide (balconies sit on the 3.2 m panels). Ceiling 2.5 m, floor slabs 10 cm. Mostly 4 sections, 5 storeys, 9-storey versions from 1966. Two-leaf windows; stairwell landings have windows. Panels smooth and painted or with a gravel finish. Flat rolled-bitumen roof, no attic. | Medium: an encyclopedia page, consistent with the WHE report. |
| Russian Wikipedia, series II-49: https://ru.wikipedia.org/wiki/II-49 | The archetypal 9-storey Moscow block (1965-1985). Dimensions on a 30 cm module; cross walls 2.7 m or 3.3 m apart. External wall panels 280-340 mm thick and **two rooms wide**. Floor slabs 140 mm. 4-section version has 143 flats. Technical attic floor and a full basement. Panel faces clad in small ceramic tile. | Medium: encyclopedia, cites the 1965 Moscow design descriptions. |
| Russian Wikipedia, series P-44: https://ru.wikipedia.org/wiki/П-44 | Ceiling 2.64 m, three-layer exterior panels 300 mm thick, floor slabs 140 mm, flat roof; facade colour schemes white-blue, white-brown (1983) and white-beige (1988). | Medium. |
| SNiP 2.08.01-89* "Residential buildings" (Gosstroy USSR, 1989): https://meganorm.ru/Data2/1/4294854/4294854790.htm | Floor-to-floor height for social housing is recommended at no more than 2.8 m; ceiling at least 2.5 m. Entrance floor at least 0.15 m above the pavement; a flight has 3 to 18 risers. Stairwells lit through windows in the outer wall on every floor. Entrance vestibules (tambour) at least 1.2 m deep in climatic regions I-III. | High: the Soviet building code itself (the 2000 reissue text; one clause is garbled in that copy). |
| GOST 11214-86 "Wooden windows and balcony doors with double glazing for residential and public buildings": https://meganorm.ru/Data2/1/4294853/4294853217.htm | Window sizes are in 100 mm modules, named height-width in decimetres (e.g. OR 15-13.5: a 15 dm high opening). 18 dm high windows only in the coldest subregions. The standard window of the period is **double-glazed: two sashes, one behind the other**. | Medium: the size tables are images in this copy, so only the designation scheme and the title were read. |

### Entrance and plinth (door recess task, 2026-12-18)
| Source | What it told us | Confidence |
|---|---|---|
| SNiP 2.08.01-89* "Residential buildings", clauses 1.16, 1.28, 1.45: https://meganorm.ru/Data2/1/4294854/4294854790.htm | 1.16: the entrance floor is at least 0.15 m above the pavement in front of the entrance. 1.28: a vestibule (tambour) at least 1.2 m deep at every outside entrance in climatic regions I-III. 1.45: exits from basements, plinth floors and technical underfloors must not connect to the residential stairwell, so the basement is entered separately and its plinth wall is not the entrance. Together, the stair-tower doorway opens near ground level, well below the 1.2 m plinth top, so it must interrupt the plinth band and not sit behind it. | High: the Soviet code. |
| Russian Wikipedia, series II-49: https://ru.wikipedia.org/wiki/II-49 | A technical basement ("техподполье") runs under the whole building, and its outer walls are keramzit-concrete plinth panels ("цокольные панели"). So the plinth is a row of precast panels with joints, and the entrance is a break in that row at the stair tower, not an opening cut through a continuous cast band. | Medium: encyclopedia. It does not describe the entrance node itself, and I found no open source that drew the plinth/jamb junction. |

### Checked against the build
- **Floor height matches.** `[block.*] floor_height = 2.8` equals the SNiP 2.08.01-89 recommended maximum for social housing, and sits between 1-464c (2.7 m) and the 2.8-3.2 m of other series (WHE). The `scene.cfg` note that it was inferred is now backed by the norm. Roof surface y = 26.40 (1.2 m plinth + 9 x 2.8 m) follows.
- **Depth matches.** `depth = 12.0` equals the typical 12 m of the WHE report (1-464c 11.5 m, series 122/135 12 or 13.8 m).
- **Window opening matches.** 1.5 x 1.45 m with a 0.85 m sill fits GOST 11214-86's 15 dm opening height. Two equal sashes plus a fortochka matches the two-leaf windows of 1-464.
- **Entrance steps match.** 3 risers of 0.15 m equal the SNiP minimum flight (3 risers) and the 0.15 m minimum rise to the entrance floor. Stairwell windows on every floor match SNiP 1.6*.
- **Mismatch: panel width and seam grid.** `panel_width = 3.0` and "each bay x floor is its own panel" gives a uniform 3.0 m seam grid. No series found uses a uniform 3.0 m step: 1-464 alternates 2.6 m and 3.2 m panels, II-49 uses 2.7 m and 3.3 m cross-wall steps with exterior panels **two rooms wide** (about 6 m, so a vertical seam only every second bay). 3.0 m is on the 30 cm module but is not a step of either series.
- **Mismatch: single glazing.** The block emits one layer of glass per window. GOST 11214-86 windows of the period are double-glazed with two sashes one behind the other, which shows as two reflections and a dark gap between panes at grazing angles.
- **Mismatch (minor): flats per floor.** Pairs of bays per flat give 3 flats per section per floor, 108 flats in the 4-section main block. The 4-section II-49 has 143 flats (about 4 per section per floor). Only matters if the interior or facade-life tracks count flats.
- **Unmodelled, not wrong:** the 1.2 m-deep entrance vestibule (SNiP 1.28) sits behind the 0.4 m door recess and is not built. Facade finish: II-49 panels were clad in small ceramic tile and 1-464 panels were painted or gravel-faced; the build uses bare concrete, which is a choice for the shading track, not a geometry error.
- **Not verified:** the 0.3 m stair-tower protrusion and the 1.2 m loggia depth. I found no source giving either dimension for these series.

## Entrance steps and walked floors (claude-1, 2026-12-19)

### What changed
- **`src/geometry/block_roof.{h,cpp}`:** `BuildPorchSteps`. Each step is one precast block with a single profile
  topology, stitched across about 1 cm columns. Nosings are either bare or carry a cast-in steel angle; the per-entrance
  mask and wear come from the footfall field in `roof_shared.h`.
  - **Bare nosings:** an elliptical chip whose size grows with footfall and impacts, capped at 28 mm (arris loss
    ≤ 45 mm).
  - **Angle nosings:** an L-shaped steel angle, with the concrete under it spalled in patches by rust jacking. Deeper
    patches open on the walked line.
  - **Treads:** dished up to 6 mm along the walked line.
  - **Cheek walls:** proud of the landing, then sloping down along the flight.
  - **Handrail:** a 42 mm pipe on three posts. In round 8 it became `MAT_TREAD` kind 3 with u along the pipe, a 12-sided
    pipe on 10-sided posts.
  - **Cheek walls (round 8):** they carry `VF_FACADE` with the band marker (`FACADE_BAND_MARK`), so they go down the
    plinth's band path in `ShadePanelScan` and take its scan and peeling paint. `IsFacadeBand` (shader_shared.h) is the
    one predicate the shader and geomtest share.
  - **geomtest:** `facade_panel` accepts a facade vertex with no panel only when it carries the band marker. The
    synthetic scene now has a band strip. New mutation: a band vertex without its marker fails `facade_panel` again.
- **`block_gen.cpp`:** the three porch boxes are now one `BuildPorchSteps` call with the same 2.5 m x 1.7 m footprint and
  the same `RecordSolid`. The loggia floor slab is now `MAT_TREAD` with a footfall map centred on the balcony door,
  traffic 0.15. claude-3 OK'd both lines.
- **`tools/rooftest.cpp`:** 18 checks:
  - footfall shape;
  - snow keep;
  - winding;
  - footprint;
  - dish depth and position;
  - chip cap and cause;
  - the angle standing proud of the worn concrete;
  - determinism.

  Each check has a mutation self-check that must fail.

### Verification
- rooftest: 18 checks, 0 failed.
- geomtest: 0 hard failure categories.
- streettest: 107 checks, 0 failed.
- run_tests: 26/26.
- BuildScene, 3 interleaved runs (geomtest): main 8.07/8.51/8.43 s, branch 8.82/8.80/8.69 s, median +0.37 s
  (budget +0.5 s).

### Restart point
The street porch is to call `BuildPorchSteps` too, as a [street] commit (patch ready). It is blocked on layoutcheck: its
`Ground()` drops steep triangles, so the ray passes through a chipped arris. The fix in progress is a [coordinator] hook:
a steep first hit counts as ground when it lies within a few cm of the walkable surface below.

## Hung washing (2026-12-21, claude-2, branch `specular/cloth`)

`hung_cloth.*` replaces the flat garments of `facade_life.cpp` and the yard's `Sheet()` boards: `HangPiece` cuts, folds and
pegs one piece on any line, `CordPoints` is the sagging cord that `block_gen.cpp` draws and `facade_life.cpp` hangs from.
References, method, the causes of the old artefacts and all numbers: `docs/agent-reports/specular.md` "Cloth shape".
`LaundryCloth` gained `lineRow`, `openCells`, `pegs` and the pegs' index range for a later simulation; the grid contract
is otherwise the same. Lines keep their pieces: the random draws are the old ones.

## Ingenuity (entrance steps)
- **Reuse:** the steps' `PanelMap` attributes carry (across, toNosing, halfWidth, going, traffic, element, kind), so the
  shader, the snow and the geometry all evaluate the same `Footfall`. `RecordSolid` and the footprint are unchanged, so
  the physics and the layout checks keep working.
- **Shortcut:** each nosing profile is evaluated in about 1 cm columns with smoothed normals, and a chip narrower than
  one column is lost. The patches of the angle spall depend on value noise only, not on a modelled water path. Both
  break up close at grazing angles.
- **How did they:** one fixed profile topology per element (fixed tread fractions, always a mid-riser point) lets every
  column stitch index to index. That removed the 2275 zero-area triangles that a variable point count made, and
  geomtest's winding check proves it.

## Roof membrane with baked snow causes (claude-1, 2026-12-19)

### What changed
- **`Roof()`:** it now collects the machine rooms, the vent stacks (warm, heat 1) and the antenna bases as
  `RoofObstacle`s. It emits the membrane last, through `BuildRoofMembrane` (`block_roof.cpp`), with the scene wind
  turned into the block's frame. The rng sequence, parapets, caps, rooms, stacks and RecordSolid lines are unchanged.
  claude-3 OK'd it.
- **`RoofCausesAt`:** bakes the causes per 0.5 m vertex. The parapet lee e-folds over 2 h and the windward drift over
  1.2 h. Obstacles cast a lee over 3 h with a 0.6 h side spread. Stacks melt a ring with a 0.6 m e-folding. Exposure is
  1 - 5 x shelter. The vertices carry panelPos = (relative depth, melt) and panelSize.y = 1.
- **rooftest:** 24 checks. The new roof checks cover drift in the machine room's lee, the stack's melt ring, depth
  ordering, and cover being monotone in depth. Mutations: a reversed wind and a cold stack both fail as they should.

### Verification
- rooftest: 24 checks, 0 failed.
- run_tests: 26/26.
- The bare-fraction rounds are in `docs/agent-reports/shading.md`.

### Round 6 shape (after claude-2's review)
- **Stacks:** a stack's lee is a drift (more snow), not a bare patch.
- **Melt:** each warm stack melts a ring that fades from 0.25 to 0.75 m round its base.
- **Upwind parapet:** a small eddy drift at its foot (0.6 h), then a scoured band from 0.4 h to about 2 h in.
- **Open field:** keeps a wind-packed cover (exposure 0.3).
- **Walked lines:** RoofSite::walks; the machine-room door to each antenna, worn with a 0.25 m sigma.
- **rooftest (26 checks):** adds the scour band inside the upwind parapet, with a reversed-wind mutation that fails as it should.

### Rounds 7-8: exact parapet, a stair-free membrane, built-up detail (2026-12-19, stopped for the night)
- **Round 7:** the parapet terms are now exact per pixel (RoofParapetAt / RoofRelDepth, shared C++/HLSL). The
  render showed the steps were still there, so they never came from the parapet. The real cause was a jump in the
  obstacle shelter at `along = +-ha` (0.7 past the windward face, 0 alongside the box). Fixed by blending across the
  box. Stacks and walks were still finer than the 0.5 m grid.
- **Membrane lines:** columns are refined over the whole roof and rows per ~3 m tile. Each line is split where
  interpolating the baked terms would miss the exact depth by more than 0.03 at the interval's middle. The bar is a
  quarter of the cover transition (0.11 relative depth at snow 0.35). Neighbouring tiles are zipped along their
  shared column through the union of both row sets, so there are no T-junctions.
- **rooftest (30 checks):**
  - The shader's reconstruction is checked against the C++ reference over a 2D patch: 0.075. The mutation (the
    uniform grid with the whole depth interpolated) gives 0.99.
  - Watertight: 0 open edges. The mutation (no zipper) gives 444.
  - Measured but rejected: tolerance 0.05 gave 0.23.
- **Detail (step 3a, `BuildRoofDetails`):** cited to GOST 10923-93 3.2 and SP 17.13330.2017 5.1.17 / 5.1.20-21 /
  5.1.24.
  - Lap beads every 0.9 m (1000 mm rolls, 100 mm side lap).
  - Repair patches, 3 mm proud with a bevel.
  - At the parapet: a 100 mm cant, the membrane 300 mm up the face, a pressure bar and a sealant bead.
  - Their MAT_ROOF vertices carry the membrane's snow terms.

### Verification
- rooftest 33/33 (after the rebase onto #76), run_tests 26/26.
- **Was over budget at d9c2633:** blocks 834k verts / 691k tris against main's 666k / 481k, BuildScene +1.3 to
  +1.8 s. The tensor line grid spent a line across the whole roof for every stack (about 8k tris a stack).
- **Fixed (2026-12-21, claude-1):** stack terms smoothed at source (Gaussian melt ring sigma 0.4 m from the stack's
  face; Gaussian side shoulder at least 0.5 m; drift lengths floored at 0.5 / 1 m; C1 Hermite across the box), and
  the membrane rebuilt as a restricted quadtree (von Herzen & Barr 1987, "Accurate triangulations of deformed,
  intersecting surfaces", SIGGRAPH; Pajarola 1998, "Large scale terrain visualization using the restricted quadtree
  triangulation", IEEE Vis): 0.5 m roots, split at 13 test points to tolerance 0.075, cells under obstacles skipped,
  2:1 balance, fans through hanging middles.
  - What drove the cost (membrane tris on the 72 m roof, removing one cause at a time): all 31.7k; no stacks 17.9k;
    no rooms 25.0k; no walks 24.2k; no antenna plinths 29.5k; none 6.6k. The stacks' lee shoulder is amplified
    about 3x through the exposure term (exposure = 0.3 - 1.5 shelter), so it needs the finest cells.
  - Tolerance sweep (rooftest dense read-back of the mesh, bar 0.11): 0.05 -> 0.049, 0.07 -> 0.075, 0.09 -> 0.103.
    Chosen 0.075 (measured 0.0753).
  - Membrane per block: 47.8k / 36.6k (line grid) -> 22.1k / 17.1k.
  - geomtest against origin/main bb0687b (steps landed), 3 interleaved runs: blocks 789.9k verts / 544.8k tris ->
    829.4k / 594.7k (+39k verts, +50k tris); BuildScene base 8459 / 9090 / 8657 ms, roof 9246 / 8857 / 8896 ms
    (median +0.24 s, budget +0.5 s).
- **Round 9c (891696e):** the plain Gaussian melt (9a, 6.0 % bare) never bared a stack's base and its side tails
  cancelled the scour band; a flat-topped melt exp(-(d/0.5)^4/2) and a compact smoothstep shoulder give 10.5 % bare
  from above (round 6: 12.9 %). Sheets: `review/shading/sidebyside/roofs/roof9c/sheet_roof_top.png` (Norilsk),
  `sheet_roof_from_above.png` (St Petersburg).
- **GPU, main bb0687b vs 9c** (perfab, 1600x900, 5 interleaved runs, median of paired deltas): roof_from_above
  +0.155 ms, roof_top +0.087, qa_gothic_canopy_top +0.005, entrance_approach +0.058, street_overview +0.064 (budget
  +0.3 ms). Not timed: street_porch, qa_entrance_door, qa_porch_side (no roof in frame).
- **Step 3b (fd794ba):** drain sumps (20 mm cosine dish, r 0.75 m, SP 17.13330.2017 5.1.25) with a cast-iron
  clamping ring and ten-rib dome grate (Zurn P100 dome 12.5 x 4.25 in,
  https://www.zoro.com/zurn-cast-iron-roof-drain-dome-p100-dome-ci/i/G4437395/ ; Josam 21508, a 4.6 in dome on a
  15.25 in body,
  https://www.webstaurantstore.com/josam-21508-z-22-15-1-4-cast-iron-roof-drain-with-cast-iron-dome-grate-and-8-no-hub-outlet/83821508Z22.html
  ; no Soviet funnel drawing found, so the size is the type's, not a GOST's); membrane aprons up stacks and the machine
  room (5.1.19-5.1.20); the exit door on a 0.3 m sill block with a step. rooftest 38/38 (sump depth, dish within
  0.7 mm, details on the dish, each with a mutation). Blocks 619.9k tris (+75k on main).
- **Upstand uv (f9dcc9a):** detail vertices took uv = roof-local (x, z), constant up a vertical face, so parapet and
  apron upstands streaked. The turned-up membrane is now unfolded onto the roof plane ((x, z) - h d, d the face's
  roof-side direction) with the tangent frame solved from that mapping; rooftest 40/40 (uv / surface area 1.00-1.41
  on steep MAT_ROOF triangles, plan uv as mutation 0.00). Sheets: `review/shading/sidebyside/roofs/roof3b/`.
- **GPU, main vs 3b** (5 runs): roof_from_above +0.085, rf_drain +0.096, rf_stack -0.180, roof_top +0.666,
  street_overview +0.375 ms. NOT a valid result: the GPU was not idle (perfab waited twice), roof_top ranged
  1.43-3.36 ms on 3b and 1.32-3.58 on main. Re-timed (7 runs, idle-gated, no waits): roof_top +0.161 ms,
  street_overview -0.053 ms (one 5.69 ms outlier on 3b, the median holds). All timed views within +0.3 ms.
- Not re-measured after 9c / 3b: BuildScene (last +0.24 s median at 4d12d08, +20k tris since).

### Round 10 (2026-12-21, after claude-2's verdict on 9c / 3b)
- **Hook marks in the snow:** printed in snow_02 (2.4 % of it under 0.7 of its mean) and in its normals (tilt 0.53 under
  0.6 of the mean, 0.30 above it). Flooring the colour alone (first pass, `roof10/first/`) left a grid from above. Colour
  and normal are now high-passed against the scan's own mip 5 (~3 cm), then floored at 0.85. Roof path of ApplySnow only.
  Scan height was left alone: it differs by 0.03-0.06 at the marks.
- **White strips over the melt rings:** lap beads halve their runs until a straight run is within 0.03 of the relative
  depth. A first version split on the keep (0.04) and still left a short strip: the lee drift multiplies it by up to 2.8.
  rooftest compares beads with the membrane's own triangles: 0.058 off, 0.738 with 1 m runs (the mutation).
- **Caps, lids, stack hoods:** RoofLedgeBox bakes the sheet's own plan, RoofLedgeRelDepth bares every edge, wider behind
  a windward one, and the cover feathers as the membrane's does (HeightBlend 0.9).
- **roof_top** reframed over the open roof: eye 10.2, 28.1, 6.0, look 16, 26.4, 8.2 (in the rf-*10 variants' cfg only).
- rooftest 45/45, run_tests 26/26. Bare from above 10.9 % (3b: 10.9 %). Sheets: `review/shading/sidebyside/roofs/roof10/`.
- **BuildScene, main 086d533 vs r10** (8 clean interleaved pairs, quiet machine, timestamped): median 9013 -> 9223 ms,
  +0.21 s (median of paired deltas +0.27, range -0.04 to +0.84; budget +0.5 s). Three earlier sets the same afternoon were
  thrown away: other agents were compiling.
- **GPU, main vs r10** (perfab, 1600x900, 5 runs, median of paired deltas; budget +0.3 ms): roof_top +0.208 ms (pairs
  +0.605, +0.208, +0.174, +0.234, -2.513: one 4.86 ms run on main). roof_from_above: cannot tell (median +0.181, pairs
  -0.915 to +1.139). Superseded by the steady timing below.
- **After the rebase onto 4x anti-aliasing (main 9cc7712), the numbers to land on.** steadyab, 1600x900, 3 rounds, main vs
  roofs, budget +0.3 ms: roof_top 1.171 -> 1.354 (**+0.183**, noise 0.078: inside even with its noise); roof_from_above
  1.842 -> 2.078 (**+0.236**, noise 0.109: inside at the median, not proven, since difference plus noise is 0.345);
  street_overview 4.076 -> 4.245 (+0.169, noise 0.294: steadyab says within noise, but all three rounds went the same way,
  +0.101, +0.112, +0.169, on a view already over its own budget); street_entry 2.603 -> 2.592 (-0.011, within noise).
  The pictures match the passed r10 ones (`roofs/roof11/pair_r10_vs_rebased.png`); the lap lines from above are fainter.
- **SnowScanDropTile (7d65729, 5822287):** the tile removal as a function beside SnowSample, for the ground snow.
  scene.ps.cso byte-identical before and after.
- **Albedo against distance** (the same ground area at 2 / 10 / 30 m, fov 50, final albedo with its snow, inverted through
  the post chain with the material forced to 0, .25, .5, .75, 1 as `review/windows/albedo_exact.py`; budget 2 %):
  open roof snow 0.6759 / 0.6745 / 0.6735 (-0.4 % at 30 m); the edge of a scour patch 0.5138 / 0.5159 / 0.5157 (+0.4 %);
  the entrance_3 landing 0.2809 / 0.2851 / 0.2859 (+1.8 %, inside the budget with little to spare). One patch each,
  1.5 x 1.5 m on the roof, 1.7 x 0.84 m on the landing (654 px at 30 m). `review/shading/sidebyside/roofs/roof10/albedo/`.
- **Known misses:** faint crack relief within ~2 m (features under 3 cm pass the high-pass); lap lines faintly visible
  through the snow from above; no snow volume or cornice; two near-black scour ovals by the parapet; plain concrete ledges
  (stack tops under the hoods) keep the flat 0.45 depth. roof_top has no reference photo of the same kind.

### Restart point
1. Round 10 PASSED the look gate (claude-2, 2:57 PM CT 2026-12-21); rebased on main 9cc7712, rebuilt, tested and timed the
   same day. Ready to land.
   Follow-ups: the scour patches beside two rooms are near twins from above (vary them by the room's position); canopy tops.
2. At landing the coordinator adds roof_from_above, roof_top (new framing), rf_drain, rf_stack, rf_exit to data/scene.cfg.

## Stair tower: storey panels with real joints (2026-12-22, claude-2, branch `geometry/tower-joints`)

- **Fault.** Each storey of the tower's face was its own panel to the shader (its own tone) but one flat rectangle beside the
  next: the tone jumped on a ruled line with no joint, and `MAT_CONCRETE` took no crop of its own, so the same cracks stood in
  the same place on every storey (`review/qa/j_tower.png`). The texture inventory did not report it.
- **Now.** `StairTower` builds each storey as one cast box of the facade's series (`MAT_PANEL`, its own crop; front and sides
  share the storey's tone) with half of the 2.5 cm joint at each neighbour. The joint turns the tower's corners, 1.5 cm deep,
  to one sealant strip on the front and both sides.
- **Lamps in joints.** claude-3 found the lower lip of a joint at entrance_2 lit green: the stairwell tube stands half a metre
  behind the wall and nothing shadows it. `InPanelJoint` (weathering.hlsli) now recognises the lips of every facade joint from
  the panel map and `Surface.slot` keeps all lamps out of them. No texture read, no new vertex data.
- **Test.** geomtest `tower_joint` and `tower_repeat`: 65 joints in the scene, each 2 to 3 cm wide, sealed on the front and
  both sides, no two storeys of a tower with one seed. Selftest: a clean tower and four faults, all caught. No test covers
  `InPanelJoint` itself; pictures `review/tower/b_*.png` against `review/tower/judge/`.
- **Cost** with the sill and roof snow of the same landing, against main 0e97674 (steadyab, 3 rounds, 1600x900):
  street_overview +0.042 ms (noise 0.403), street_entry -0.150 (0.255), yard_walk -0.084 (0.155).
- **Known misses.** Neighbouring storeys differ in tone as strongly as facade panels do (one dark first storey at entrance_1).

### Ingenuity (stair tower)
- The tower reuses the wall's own panel, joint and scan rules, so one shader path and one set of dimensions serve both.
- The check reads the finished mesh through the entrance frames, not the generator's numbers, so it also holds for a tower
  built some other way.
- Judged by claude-3, not by its builder. References: the joint dimensions are those of the facade ("Panel seams" above).
