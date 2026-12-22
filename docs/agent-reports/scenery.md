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

## Trees: old bark, round trunks, snow with a cause (2026-12-21)

`src/geometry/scenery_trees.cpp`, `src/geometry/bark_relief.h`, `src/shared/bark_shared.h`, `shaders/bark.hlsli`, `tools/treetest.cpp`.

### References

No photo or file was saved for this work on purpose; photos are links. Two PDF links (Juola 2022, EUFORGEN) were stored by the fetch tool in the session's own temporary folder; neither file was opened or used.

| Source | What it told us | Confidence |
|---|---|---|
| Juola, Hovi, Rautiainen, "Multiangular spectra of tree bark", *Silva Fennica* 54(4), 2020: https://www.silvafennica.fi/article/10331 | Nadir reflectance factors: birch 0.22-0.55, pine 0.07-0.61, spruce 0.07-0.53. The ranges span all measured wavelengths, near infrared included, so they bound the visible albedo loosely. | High for the numbers, medium as visible albedo |
| Juola et al., "A spectral analysis of stem bark for boreal and temperate tree species", *Ecology and Evolution*, 2022 (web text): https://pmc.ncbi.nlm.nih.gov/articles/PMC8928865/ | In the visible, linden is in the brighter group, aspen in the darker, birch between. Median DBH of its trees: linden 31 cm (18-48), aspen 29 cm (20-44), birch 25 cm (15-36). No visible values in the text. | High |
| Woodland Trust, silver birch: https://www.woodlandtrust.org.uk/trees-woods-and-wildlife/british-trees/a-z-of-british-trees/silver-birch/ ; SAPS: https://www.saps.org.uk/trees/birchs.htm | White bark above, dark diamond-shaped fissures, black and rugged at the base. | High |
| English Wikipedia, "Betula pendula" (search excerpt): https://en.wikipedia.org/wiki/Betula_pendula | Trunk usually under 40 cm. The build's birches are 22-30 cm. | Medium |
| Great Russian Encyclopedia, small-leaved linden: https://bigenc.ru/c/lipa-melkolistnaia-650b2a | Lengthwise-furrowed bark. | Medium (search excerpt) |
| Hilbert et al. 2020, trunk flare models, reported by the University of Florida: https://blogs.ifas.ufl.edu/news/2020/03/09/conflict-between-trees-and-streets-yes-but-uf-scientists-find-equation-to-ease-tension/ ; a Hong Kong study of 1,100 street trees: https://auf.isa-arbor.com/content/48/4/217 | A 50 inch live oak has an 85 inch flare (1.7 times). Earlier regressions have slopes of about 1.3 to 1.9. | Medium-high; other species than ours |
| "Unwelcome, Dear": poplars in post-Soviet cities, Arcadia: https://www.environmentandsociety.org/arcadia/unwelcome-dear-poplar-trees-northern-kazakhstans-post-soviet-cityscapes | Mass planting from the 1930s; poplars line the streets, trunks half whitewashed in spring. | High for the practice (whitewash not built) |
| Altapress, Barnaul: https://altapress.ru/story/pochemu-v-barnaule-postoyanno-obrezayut-topolya-134407 | City poplars date from the 1960s, as old as the khrushchyovkas; cut back hard, then shaped every three years. | Medium: local press |
| NOAA photo, Germantown (USA) 2010: https://noaa.gov/media/56216 | Caption: snow on the tree shows the storm's wind direction. | Medium: caption read, photo not seen |
| Photo links for the sheet (Wikimedia Commons; file names read, photos not viewed): https://commons.wikimedia.org/wiki/Category:Populus_nigra_(bark) , https://commons.wikimedia.org/wiki/Category:Tilia_cordata_(bark) , https://commons.wikimedia.org/wiki/Category:Betula_pendula_(bark) | Poplar, linden and birch trunks. | For the judge to open |

**Not found:** a furrow depth in millimetres for linden, poplar or willow. The relief depth comes from the scan: its height gradients against its normal map give 48 mm per unit height at the 1 m tile (correlation 0.72), so about 28 mm between the 2nd and 98th percentile. Soviet courtyard trunk diameters were not found either; the sizes are main's (linden and poplar 0.5-0.76 m, pollards 0.5-0.6 m).

### What was built

- **Contract and grain rule** (`src/shared/bark_shared.h`, compiled by C++ and HLSL). MAT_BARK vertices carry the species, the stem's own and reference radius, a fork-shelter value and the scan's lattice vector in fields this material did not use. The scan was photographed with its furrows 32.5 degrees off vertical. A turned tile does not close round a trunk; a tile sheared onto one of its own lattice vectors does. So the bark has no seam and its furrows run along the stem. The price is a shear of up to 13 degrees.
- **Species.** Linden, poplar and pollard use the scan at 0.07-0.20 albedo. Birch keeps white bark (0.22-0.55) with lenticels and black diamonds, and has a black furrowed foot 0.5-1.5 m high, blended by height and by the scan's own height map, so cracks appear before ridges do. On limbs the furrows open gradually with girth and are half open at 6-7 cm across; shoots are smooth.
- **Stems** (`StemMesher`). Smooth centre lines; as many sides as keep the outline within one pixel at 2 m, or from eye height for higher parts; real furrow relief of about 3 cm below 3 m; root flare along the old root directions, flattening out as it goes under; collars where limbs leave the trunk; smooth bends in shoots lower than 4 m, on birches 7 m. A limb starts deep enough in its trunk that its open first ring stays hidden. Tree positions, kinds and collisions are unchanged.
- **Snow.** Caps lie on limbs and in forks (`BarkSnowCap`). On standing stems wind-driven snow is a dusting (`BarkSnowBand`): full within 25 degrees of the south-westerly, gone by 50, broken off along the stem, different per tree. It is a fill level raised against the bark's height, so furrows hold it and ridges stay bare. The trees add no snow to the ground: a drift at a trunk belongs to the ground snow, which bakes it into the ground. One tree in fourteen is sheltered and nearly bare. The geometry and the shader read the same functions.
- **Wetness.** Standing bark takes no water film (one line in `ApplyWetness`): cork soaks it up, and a film over the scan's ridges made bright single-pixel specks.

### The hard grey and brown step across a trunk

It is the sun's shadow of the garage row's roof edge, not snow or wetness. Rays traced to the sun from the trunks at (-16.5, -29.6) and (-5.3, -29.7) hit the garages 7 m away up to 1.4 m height and are clear from 1.6 m. The shadow filter has a fixed width, so the edge is as sharp at 7 m as at 7 cm. The penumbra is engine work (coordinator, 2026-12-21).

### Tests

`treetest` checks nine rules and catches eleven planted mistakes: species codes and closed seam (a lost species, an open seam), grain and slope (a scan left unturned), sides by radius (main's eight-sided trunk), roots (feet in the air, one spike), 270,000 triangles, windward snow (wind reversed), the dusting on stems: one arc, its angle, its cover, its breaks (round 2's splashes, round 3's whitewash), sheltered trees, albedo ranges (a white foot). Its winding check now tests all three vertex normals. `albedotest` measures the scan again: mean colour, furrow angle (32.3 degrees), mean height, and the 64 x 64 relief table (rms error 0.0011).

### Measurements

Base: `coordinator/land-ground-snow` at e3629c8, against this branch rebased on it. 2026-12-21, RTX 5070, 1600x900.

| What | Base | Trees | Difference | Budget |
|---|---|---|---|---|
| GPU `street_entry` | 2.660 ms | 2.780 ms | +0.120 ms, noise 0.183 | +0.10: cannot tell, median over |
| GPU `street_overview` | 4.306 ms | 4.405 ms | +0.099 ms, noise 0.374 | +0.10: cannot tell, median at the limit |
| GPU `yard_walk` | 2.657 ms | 2.824 ms | +0.167 ms, noise 0.099 | +0.10: **over** (median; more than the noise) |
| BuildScene (`geomtest`) | 9279 ms | 8838 ms | -0.44 s; 8 pairs, -0.48 to -0.28 | +0.3 s: met |
| Triangles, all trees | 160,383 (9cc7712) | 259,978 | +99,595 | 270,000 in total: met |
| Vertices, all trees | 320,467 (9cc7712) | 171,971 | -148,496 | none |

GPU: `steadyab.py`, 5 rounds of 1.5 s. The first round was restless (spread up to 0.36 ms) and sets most of the noise. The trees were slower in all 15 paired rounds. Nearly all of the cost is in the scene pass (+0.114, +0.107 and +0.163 ms). `steadyab` itself answers "cannot tell" for +0.10 ms; it does not say the budget is met.

Not separated: how much comes from pixels and how much from the extra triangles. Proposed cut, not built: skip what is smaller than a pixel. `ShadeBark` evaluates its mottling, paper and lenticel noises, and `BarkSnow` its snow scan and fine grain, at every distance; past the footprint where they average out, their means would do. If that is not enough, fewer triangles in the shoots above 7 m.

### Guessed, and what still gives it away

- **Furrow depth** (about 3 cm) comes from the scan, not from a cited measurement of linden, poplar or willow. The scan is one willow bark; linden and poplar differ only in level and mask, so a botanist would see one bark on three species.
- **Flare, snow arc and cover** (25 and 50 degrees, about 62 % in the core, one sheltered tree in fourteen) were set with the coordinator by eye. The wind direction is the scene's; no source gives these numbers.
- **Relief stops at 3 m.** Above it the outline of trunk and limbs is smooth.
- **Bright specks** remain on wet roots (`linden_foot`, about 760,770). The coordinator traced them to the film's roughness; the fix is another track's.
- **The shadow step** across the trunks stays hard until the engine has a penumbra.
- **Photos** are links that the builder did not view; the comparison sheet therefore has base and render only.

### Request to the shading track

`ApplySnow` no longer runs on MAT_BARK, so its entry in `SnowMaterialBias` (`snow.hlsli`) can go. That file was not touched here.

## Statue build time (claude-3, 2026-12-22, branch `scenery/statue-speed`)

- **Cause:** 95% of the statue's time was two loops on one thread that evaluate the figure's distance field (about 45 smooth unions a call): the grid fill and the Newton steps and gradients of every vertex. Exposure took most of the rest.
- **Change** (`scenery_statue.cpp`): the three loops run on up to 16 threads (`ParallelFor`). Each index writes only its own slots and the vertices keep the grid's order, so the mesh does not depend on the thread count.
- **Proof:** FNV-1a over all 45,334 vertices and 263,973 indices, old build and new: `b8803de724d47fe8` and `a5835cbf914a9805`, the same in five runs of the new code. The hash was a temporary print in scenetracktest, not committed. Shipped `grid_cell` only.
- **Time** (scenetracktest, runs alternated, other agents building at the time): best 1,065 ms to 156 ms; new runs 545 (the first), 198, 243, 156, 169 ms. The whole BuildScene was not timed.
- **Rejected:** skipping body parts far from the point. The smooth union returns `b + (a - b)` there, which rounds differently from `a`, so the bytes would change.
- **Limit:** the gain is threads, not less work: a machine with few cores gains little.
- **Task log line:** 2026-12-22, claude-3, statue built on all cores: 1.07 s to 0.16 s, byte-identical mesh.

## Issues
- Tree branches enter the main block. The trees agent should repel or clip branches at footprints; the trunks themselves are clear.
- The verge step (7 cm) is hidden by curbs only. A missing curb stone would expose it, so broken stones are tilted or cracked, never removed.
- Footprints are AABBs, which is exact only for blocks rotated by 0/90/180/270°.

## Ingenuity

- **Reuse:** `ComputeSite` supplies the footprints, verges and street plan used for the ground grid and by the seam check. Trees and props reuse `SiteBlocked` for placement. The street builder consumes the same `ScenerySite` and street plan (`src/geometry/scenery.cpp:770–799`). **Trees:** `BarkPickLattice` and `BarkScanUv` (`src/shared/bark_shared.h`) wrap any tiling scan round any tube with its grain along the axis and no seam; logs, wooden poles, ropes and lagged pipes can use them. `BarkSnowBand` gives lamp posts and poles the same windward snow.
- **Shortcut:** Ground lines follow rectilinear plan boundaries. Footprint AABBs fit blocks rotated by multiples of 90°. The grid has height splits at raised verges and where ground drops below slabs. Curbs, slab sides, and the curved fillets use separate meshes. The ground-grid check does not certify contact with every stone. The split grid breaks where a tipped or cracked curb stone leaves a verge height step open: `scenerytest`'s step-cover check (#27) found 12 such runs, 48 to 487 mm long (`docs/agent-reports/street.md` §8). **Trees:** avoided: hiding a texture seam behind the trunk. Taken on purpose: furrow relief is real only below 3 m and only on trunks. Above that it is shading, so a ladder or a balcony within 1 m of a crown would show a smooth outline.
- **How did they:** `scenerytest` compares indexed ground-edge chains on the requested verge and street borders, including straight curb runs on those lines. It found 113 requested seams and 3,448 measured spans at a 1 mm tolerance, with zero missing or off-line spans, T-junction intervals, or missing required corners. The ground is not watertight in height: 482 spans exceeded the tolerance, with a worst step of 81.33 mm on the rear verge at z = 15 m. Moving one incident edge sideways by 5 mm yielded one missing span, and raising it by 5 mm yielded one height mismatch. **Trees:** one sheared lattice map drives furrow geometry, shading normal, colour and where snow catches, so they cannot disagree. `treetest` proves the seam closes on every vertex and that the shading slope is the relief's own derivative, for 36 girths.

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
