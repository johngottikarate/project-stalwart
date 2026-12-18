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

- **Reuse:** `ComputeSite` supplies the footprints, verges and street plan used for the ground grid and by the seam check. Trees and props reuse `SiteBlocked` for placement. The street builder consumes the same `ScenerySite` and street plan (`src/geometry/scenery.cpp:770–799`).
- **Shortcut:** Ground lines follow rectilinear plan boundaries. Footprint AABBs fit blocks rotated by multiples of 90°. The grid has height splits at raised verges and where ground drops below slabs. Curbs, slab sides, and the curved fillets use separate meshes. The ground-grid check does not certify contact with every stone. The split grid breaks where a tipped or cracked curb stone leaves a verge height step open: `scenerytest`'s step-cover check (#27) found 12 such runs, 48 to 487 mm long (`docs/agent-reports/street.md` §8).
- **How did they:** `scenerytest` compares indexed ground-edge chains on the requested verge and street borders, including straight curb runs on those lines. It found 113 requested seams and 3,448 measured spans at a 1 mm tolerance, with zero missing or off-line spans, T-junction intervals, or missing required corners. The ground is not watertight in height: 482 spans exceeded the tolerance, with a worst step of 81.33 mm on the rear verge at z = 15 m. Moving one incident edge sideways by 5 mm yielded one missing span, and raising it by 5 mm yielded one height mismatch.

The 1 mm tolerance exceeds float round-off at courtyard scale and resolves both the generator's 50 mm grid-line merge and its 30 mm slab undercut. Spans can overlap where a curb run and a plan border share a line. Ordinary `scenerytest` rejects broken plan topology and failed mutation checks while reporting existing height steps. `build-sendbacks\scenerytest.exe --strict-seams` also fails on height discontinuities. Curved curb faces, their physical overlap with the ground, and the spaces between individual stones are outside this test.

## References

Added afterwards by the research-scene agent (2026-12-17). The ground, square, statue and playground were
built without cited sources; these are the references they were checked against. Findings are not fixes:
the owning agents or the coordinator decide.

| Source | What it told us | Confidence |
|---|---|---|
| SNiP 2.07.01-89* "Urban planning: planning and development of urban and rural settlements" (Gosstroy USSR, 1989), clause 2.13 and its table of courtyard sites: https://base.garant.ru/2305985/ | Courtyard sites and their minimum distance from the windows of homes: children's playgrounds 0.7 m² per resident, at least 12 m from windows; adult rest areas 0.1 m² per resident, 10 m; sports 2.0 m² per resident, 10-40 m; household sites (drying laundry, carpet beating) 20 m; dog walking 40 m. | Medium-high: the norm itself, but this copy's text is mis-encoded, so the numbers were read from table fragments (they agree with other copies the search found). |
| GOST 17608-91 "Concrete footway slabs" (USSR standard): https://files.stroyinf.ru/Data2/1/4294853/4294853373.htm | Square footway slabs come in sizes from 200 mm to 1000 x 1000 mm (types 8K.8 and 8K.10, 80-100 mm thick); 375, 500 and 750 mm squares are the common intermediate sizes. | Medium-high: the standard's appendix table (partly garbled in this copy). |
| Meduza, on the photobook *Soviet Playgrounds* (Zupagrafika, 2022): https://meduza.io/feature/2026/03/21/vot-by-vernutsya-v-detstvo-skatitsya-s-gorki-sest-v-zvezdolet-na-detskoy-ploschadke-sdelat-solnyshko-na-obluplennyh-kachelyah-kstati-a-kak-voznikli-vse-eti-konstruktsii | From the Khrushchev era, microdistrict courtyards mostly got cheap standard pieces: swings, slides, horizontal bars, sandboxes; space-age rockets and planets from the 1960s. It shows a 1970s globe climber in a Vilnius courtyard. Designers were rarely named. | Medium: journalism built on a documented photobook; no dimensions. |
| *Magnitogorsky Metall* (city newspaper), "Encyclopedia of the city", 15 Feb 2018, on the monument "Worker" in Magnitogorsk: https://magmetall.ru/upload/archive/a9e/a9e27c83db64db019fdb97b432ca418f.pdf | A real Soviet civic worker statue (shown 1967, installed 1970): figure 4.75 m high, forged (chased) copper; pedestal of brick faced with marble; whole composition 10.5 m high. | Medium: local newspaper, numbers read from the PDF text. |
| "Worker and Kolkhoz Woman" (Mukhina, 1937), English Wikipedia: https://en.wikipedia.org/wiki/Worker_and_Kolkhoz_Woman | The canonical worker-with-hammer figure: 24.5 m of 0.5 mm stainless-steel sheet over a frame; 10 m pedestal in 1937 (34.5 m total), a 34.5 m pavilion-pedestal since 2009. | High for the facts; it is a national landmark, far larger than a district statue. |
| Petiti et al., "The Effect of Exposure Condition on the Composition of the Corrosion Layers of the San Carlone of Arona", *Heritage* 6(12), 2023: https://www.mdpi.com/2571-9408/6/12/395 | Outdoor copper-alloy statues are dominated by black and green patinas; the surface first darkens to brown-black and a greenish patina follows after several years; rain-exposed and sheltered areas carry different corrosion products. | High: peer-reviewed conservation study (the San Carlone is copper sheet, a close analogue of bronze). |

### Ground, verges and curbs (2026-12-18 gate 3 pass)

The ground grid, verges and curbs above were built without cited sources. These are the sources they rest on, shared with the street track (`street.md` S4, S15), which built the skirts that close the verge steps. Added by claude-3.

| Source | What it told us | Where it applies |
|---|---|---|
| GOST 6665-91 "Concrete and reinforced concrete curbs", at https://dnaop.com/html/65991/doc-%D0%93%D0%9E%D0%A1%D0%A2_6665-91 and https://meganorm.ru/mega_doc/norm/gost_gosudarstvennyj-standart/5/gost_6665-91_mezhgosudarstvennyy_standart_kamni_betonnye_i.html | The road curb BR 100.30.15 is 1.0 m long, 0.30 m high and 0.15 m thick and separates drives from sidewalks and lawns; the exposure above the gutter is about 0.15 m (street S1). A smaller garden curb, BR 100.20.8, edges lawns. | The courtyard curbs are about 1 m stones (matches), with `curb_height = 0.14` exposed (about the 0.15 m reveal). Only the exposed part is modelled, so a tipped stone shows no buried 0.16 m below grade. The verge is raised 7 cm behind it. |
| ENiR E17-43 "Installation of curb stones (straight and curved)", at https://dnaop.com/html/54406_10.html | Curb stones stand in a dug earth trench on a concrete or a sand, gravel or crushed-stone base; sand and gravel is the cheapest in the labour tables, and joints are filled with mortar. | A stone on a sand base can sink and tip, which is what the roughly 11 % broken stones (tipped and sunk, or cracked in two) stand for. What shows behind a tipped stone is bedding soil, which is why the verge step is closed with soil (`MAT_DIRT`), not left as a dark slot. |

**Close-ups of those steps.** `scenerytest` proves the seams in numbers only. The renders are in `street.md` §8.1: three 0.75 m eye-height close-ups, `closeup/far_back`, `closeup/main_return` and `closeup/far_front` (`*_{base,verge}.png`, `--camera`). They show a tipped stone, the x = −36 return and a cracked stone, before and after the skirt. Each is a different place and side of the verge, not one angle repeated.

### Checked against the build
- **Playground distance matches.** The playground at (-14, -26) is about 26 m from the main block's courtyard windows at z = 0, over the 12 m minimum of SNiP 2.07.01-89. The square's benches (ring of radius 8.5 m round (26, -30)) are about 21 m from the windows, over the 10 m for adult rest areas.
- **Mismatch: playground area.** The norm asks for 0.7 m² per resident. Main and far blocks have 108 flats each in the build (3 per section per floor); at about 3 residents per flat (my assumption) that is roughly 650 people and about 450 m² of playground. The build has one patch: `[scenery] playground_size = 14, 10` (140 m²), and `BuildPlayground` in `scenery_props.cpp` actually lays a 10 x 8 m dirt patch (80 m²) regardless of that key. Both are 3-5 times under the norm, and the key and the code disagree.
- **Mismatch (minor): playground equipment.** A climbing globe and one swing frame. Sources put swings, slides, horizontal bars and a sandbox in nearly every courtyard; slide, bars and sandbox are missing.
- **Square slabs match.** The square's 1 x 1 m slabs are a real GOST 17608-91 size (8K). The smaller 375-750 mm squares were at least as common for footpaths.
- **Statue size matches; plinth is low.** The 4.2 m figure (`figure_scale` 2.25) is close to the 4.75 m Magnitogorsk "Worker". Plinth-to-figure height ratio is 2.92 / 4.2 = 0.70 in the build, against about 1.2 for Magnitogorsk (5.75 m of pedestal and steps under 4.75 m) and 0.41 for Mukhina's 1937 pedestal. Within the range, on the low side for a district monument meant to be looked up at.
- **Mismatch: statue material is unweathered.** `[material.statue]` is metal 0.7, rough 0.7, a brown tint over the rust texture, and `shaders/statue.hlsli` is still the coordinator's empty placeholder. Decades-old outdoor bronze carries a non-metallic brown-black and green patina (Petiti et al.), so most of the surface should be dielectric, with metal showing only where hands polish it (the handle polish the builder already bakes). The real worker statues found were forged copper and stainless sheet; I found no source for how common cast bronze versus painted concrete was for small district statues, so that choice is unverified.
