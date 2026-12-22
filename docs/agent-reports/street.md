# Street track report: one street-to-entrance route

Status: **done** (street subagent, resumed 19:35 CST). The route builds, streettest passes 84/84, and layoutcheck has no street, porch or vehicle failure except three containment rows that the validator cannot express for outdoor objects (§7).

## 1. Sources and how each changed the design

| # | Source | What it told us | Uncertainty | Decision it changes |
|---|---|---|---|---|
| S1 | SNiP 2.07.01-89* "Urban planning. Planning and development of urban and rural settlements" (Gosstroy USSR 16 May 1989 No. 78, reprint 1994), full text at [meganorm.ru](https://meganorm.ru/Data2/1/4294854/4294854799.htm) | p. 2.9*: single-lane drives get passing places 6 m wide and 15 m long at least every 75 m; drives along facades with entrances are 5.5 m wide; two-lane drives serve buildings of 5+ storeys. Dead ends are at most 150 m and end in a turning area. Sidewalks are raised 15 cm above the drive; crossings are at one level with a ramp of 1.5 m (secondary drives) or 3 m. Table 8*: main drive 2 lanes of 2.75 m with a 1.0 m sidewalk, secondary drive 1 lane of 3.5 m. p. 6.22*: curb radii 5 m on local streets, 6–8 m in constrained conditions. Table 2: play areas 12 m from windows, rest areas 10 m, household areas 20 m; refuse container pads at least 20 m from play, rest and sports areas. Appendix 1 item 2*: the edge of a fire-access drive is 5–8 m from the wall for buildings up to 10 storeys, with no fences or tree rows in that strip. Table 10: open parking for up to 10 cars at least 10 m from dwellings. | The 1994 reprint carries 1990–93 amendments, so the 1970s–80s originals (SNiP II-60-75*) may differ slightly. The turning-area size is not printed in the excerpt that was read. | Drive 5.5 m wide (two lanes) at the facade with the entrances. Near curb 5.0 m from the facade (fire access). Sidewalks raised 0.15 m. The accessible crossing uses 6 m ramps with 0.6 m landings (see §3: 3.5 m ramps measured 5.9 % on the mesh). Curb fillets at the mouth have a 6 m radius. Dead end under 150 m (125 m). |
| S2 | Secondary summaries of the same norm (search results quoting p. 3.29 of a regional code and a commentary) | Dead ends end in turning areas at least **12 × 12 m**; the same size applies at refuse pads where vehicles must turn. | Secondary sources only. The 15 × 15 m figure for refuse trucks in the HANDOFF was not confirmed. | The turning area is 18 × 16 m, which exceeds both figures. Its size was derived from the truck's swept three-point turn (see §3). |
| S3 | SanPiN 42-128-4690-88 "Sanitary rules for the upkeep of populated areas" (Ministry of Health USSR, 5 Aug 1988), text at [dnaop.com](https://dnaop.com/html/57301/doc-%D0%A1%D0%9F_4690-88) | p. 2.2.3: container pads are **at least 20 m and at most 100 m** from dwellings, children's institutions, sports grounds and rest areas, and hold no more than 5 containers. p. 2.1.3: the pad needs an impervious surface and convenient vehicle access, ideally screened by greenery. | Only part 1 of 3 of the text was read. | The bin pad sits beside the turning area, 25+ m from the nearest window and 72 m from entrance_2, with 4 containers. It is a concrete pad flush with the asphalt (dropped curb), with the enclosure built by courtyard life. |
| S4 | GOST 6665-91 "Concrete and reinforced concrete curbs", at [dnaop.com](https://dnaop.com/html/65991/doc-%D0%93%D0%9E%D0%A1%D0%A2_6665-91) and [meganorm.ru](https://meganorm.ru/mega_doc/norm/gost_gosudarstvennyj-standart/5/gost_6665-91_mezhgosudarstvennyy_standart_kamni_betonnye_i.html) | BR 100.30.15 (1.0 m long, 0.30 m high, 0.15 m thick) separates courtyard drives from sidewalks and lawns. BV 100.30.15 is used at driveway entries. A smaller garden curb (BR 100.20.8) edges lawns. | Exposure above the gutter is taken from S1 (15 cm), not from GOST. | Road curbs are 1.0 × 0.30 × 0.15 m stones, exposed 0.15 m. Garden curbs are 0.20 × 0.08 m, 2 cm above the sidewalk. |
| S5 | Kolesa.ru, history of Soviet refuse trucks ([link](https://www.kolesa.ru/article/te-chto-grokhochut-po-utram-istoriya-sovetskikh-musorovozov)) | 1970s–80s courtyard trucks were GAZ-53A based: the M-30A container carrier (eight 750 l containers, crane reach 2.7 m) and the 53M rear-loading body truck, later the KO-413 (GAZ-53-14) with a side manipulator. | No turning radius given. | The design vehicle is a GAZ-53 based body truck. Containers are the 0.75 m³ steel type. |
| S6 | GAZ-53 dimensions: [Wikipedia](https://en.wikipedia.org/wiki/GAZ-53) and [legion.wplus.net](https://legion.wplus.net/guide/army/tr/gaz53.shtml) | GAZ-53A is 6.395 m long and 2.38 m wide, with a 3.70 m wheelbase and a 2.22 m cab height. | The turning radius is **not found**. The commonly quoted figure of about 8 m (outer front wheel) is unverified. | The truck needs a centreline radius of at least 7.2 m (8 m outer wheel minus half the track). The swept band is 3.4 m (body 2.4 m plus about 0.9 m of off-tracking at R 8 with a 3.7 m wheelbase). The clear height is 3.5 m. |
| S7 | VAZ-2101 dimensions: [ru.wikipedia](https://ru.wikipedia.org/wiki/ВАЗ-2101) | 4.073 × 1.611 × 1.382 m, 2.424 m wheelbase. | No turning circle found. The auto.ru specification page returned a CAPTCHA and was not used. | The car needs a centreline radius of at least 4.8 m (about 5.5 m outer). The swept band is 2.2 m. Bays are 2.5 × 5.0 m. |
| S8 | Lighting catalogue texts found by search (RKU/ZhKU luminaires); [dnaop excerpt](https://dnaop.com/html/33038_2.html) | RKU luminaires take mercury DRL lamps (125–400 W) and ZhKU take sodium lamps (70–250 W). Both were used for streets with medium or low traffic and for courtyards. Microdistrict streets are lit from poles or cables. | No norm for pole spacing or height was found. The 35 m spacing and 9 m height are an assumption. | Street lamps are cobra heads on tapered concrete poles in the lawn strip, 35 m apart, with cold DRL light. The courtyard keeps its sodium lamps. |
| S9 | Sewer and road norms found by search: [normacs discussion of SP 35.13330 p. 5.76](https://www.normacs.info/profiles/11864); DSTU-N B V.2.5-61 | Water-receiving surfaces have at least 20‰ cross-fall. The minimum gutter grade is 5‰ (4‰ under reconstruction). Inlets go at low points, every 50–80 (up to 100) m depending on grade. | These are modern successors to the Soviet texts, so the numbers are indicative only. | Street cross-fall is 2% to both gutters. The drive has 1.5% one-way cross-fall, which is below the norm, as is common on old courtyard drives. Its gutter has a 6 cm sag between inlets about 26 m apart (about 5‰). Inlets sit exactly at the profile's low points, and the test checks this. |
| S10 | Accessibility (search result quoting a lecture on SNiP 35-01-2001) | Pram and wheelchair paths have a longitudinal slope of 5–50‰ and a cross slope of 15–25‰. A drop at a crossing is at most 0.015 m (SP 59.13330, from memory). | Post-Soviet code. The 0.015 m figure is unverified. | The accessible route stays at or below 5% and has no lip higher than 2 cm. Dropped curbs stand 0.015 m above the gutter. |
| S11 | [Wikipedia: Mikrorayon](https://en.wikipedia.org/wiki/Mikrorayon) | Through streets bound microdistricts and do not cross them. Entrances to a microdistrict are at most 300 m apart. | General. | The public street runs along the site edge, and the courtyard is served by a dead-end drive only. |
| S12 | [gw2ru: a typical Soviet courtyard](https://www.gw2ru.com/lifestyle/234631-typical-soviet-courtyard) | Benches by the entrances, a carpet-beating frame and laundry area kept apart from children, and cars repaired in the yard. | Social description only. | A bench and a litter urn stand at the porch. Existing courtyard life is kept. |
| S13 | Retrofit pram-ramp makers: [pandus-msk.ru, pram ramps](https://www.pandus-msk.ru/shop/pandusy/pandus-dlya-detskikh-kolyasok/) and its [universal ramp sheet](https://www.pandus-msk.ru/upload/public_files/%D0%A3%D0%BD%D0%B8%D0%B2%D0%B5%D1%80%D1%81%D0%B0%D0%BB%D1%8C%D0%BD%D1%8B%D0%B9%20%D0%BF%D0%B0%D0%BD%D0%B4%D1%83%D1%81.pdf) (seen as search excerpts) | Stair pram rails are two steel channels about 200 mm wide (allowing for twin pram wheels), 300 mm apart ("the minimum for comfortable movement with a pram"), about 700 mm overall. | Commercial and modern. No date for when they appeared. | The two channels are 200 mm wide, 300 mm apart and 700 mm overall, laid flanges up as wheel troughs. |
| S14 | [bouw.ru: requirements for pram ramps](https://bouw.ru/article/trebovaniya-k-pandusu-dlya-detskih-kolyasok) (cites GOST R 51261 and SNiP 35-01-2001) | Channels about 20 cm wide; tie strips up to 5 × 40 mm; at least 50 mm clear of walls and railings; fixed ramps at entrance steps, installed on residents' written application to the management company. A real ramp is at most 8 % with risers of at most 15 cm. | Post-2001 rules. Installation through the management company implies the 1990s–2000s retrofit; the date is not stated. | Pram rails, not a ramp: the 0.26 m rise would need a 3.2 m ramp at 8 %, which the period porch never had. The rails have 40 × 5 mm tie strips, the canopy posts were moved off the steps so the rails keep 55 mm clear, and the accessible (level) route ends at the foot of the rails. |
| S15 | ENiR E17-43 "Installation of curb stones (straight and curved)", in the Soviet road-construction norms, at [dnaop.com](https://dnaop.com/html/54406_10.html) | Curb stones stand in a dug earth trench ("земляной ящик") on a base that is either concrete (cast in formwork) or sand, gravel or crushed stone; the sand/gravel base is the cheapest option in the labour tables. Joints are filled with cement mortar. | The page does not show the edition year or describe the backfill. A road technology card found in the same search (not opened) says the back side of the trench is backfilled with soil and the front side with concrete or asphalt. | Behind a courtyard curb the bed and backfill are sand and soil, so the skirt that closes the verge step is soil (`MAT_DIRT`): where a stone has sunk, tipped or cracked you see bedding soil, not a dark slot. |
| S16 | [pavingexpert.com, kerb and edging installation](https://www.pavingexpert.com/edging3) | Kerbs are bedded on a concrete bed 100 to 150 mm thick, and the haunching at the back finishes 25 to 50 mm below the top of the kerb and covers at least half its depth. | Modern UK practice, not Soviet. | On a haunched kerb the face behind a tipped stone would be grey concrete, not soil. Stalwart's courtyard curbs follow S15's sand base, so the skirt is soil; a concrete haunch would be a material swap on the same faces. |

From general knowledge (not sourced online, so treat it as an assumption): nine-storey panel blocks drain their roofs through **internal downpipes** to the storm sewer, so the facade has no downpipes or splash blocks. Porches on 1970s–80s blocks are a cast landing with two or three risers and a cantilevered or post-supported slab canopy. Pram rails and an intercom on a steel door were added in the 1990s–2000s.

Searches that failed: aerial photographs and plans of a specific microdistrict (the deepbaltic article was unreachable), a porch construction drawing (series II-49 / 111-121) and the Magnitogorsk canopy design code (403). Those details are inferred and recorded as uncertain.

## 2. Street section and route plan (world metres; main block facade z = 0, x −36..36, courtyard side −Z)

Courtyard frontage, measured outward from the facade:

| Out (m) | Element | Height |
|---|---|---|
| 0 – 3.35 | front lawn (raised verge, MAT_DIRT); porches sit on it | +0.07 |
| 3.35 – 3.43 | garden curb BR 100.20.8 | sidewalk + 0.02 |
| 3.35 – 4.85 | frontage sidewalk, asphalt, 1.5 m | drive datum + 0.15 |
| 4.85 – 5.00 | road curb BR 100.30.15 | gutter + 0.15 |
| 5.00 – 10.50 | courtyard drive, 5.5 m, 2 lanes, 1.5% fall to the far gutter | +0.03 → −0.05 (+ sag) |
| 10.50 – 15.50 | perpendicular parking pockets A (x 15.0–23: end bay A0 3.0 m, then 2 × 2.5 m) and B (x 28–35.5, 3 × 2.5 m), 5 m deep | rising 1% away |
| 10.65 – 12.15 | snow bank behind the far curb (gaps at walkways, pockets, inlets, camera corridors) | 0.45 – 0.75 high |

Public street (runs along z, centreline x = 58):

| x (m) | Element |
|---|---|
| 48.0 – 50.25 | lawn |
| 50.25 – 52.5 | west sidewalk, 2.25 m, garden curbs both sides |
| 52.5 – 54.35 | lawn strip: concrete lamp poles every 35 m, snow bank |
| 54.35 – 54.5 | road curb |
| 54.5 – 61.5 | carriageway, 2 × 3.5 m, crowned, 2% to both gutters, inlet pairs every 45 m at the low points |
| 61.5 – 61.65 | road curb |
| 61.65 – 63.9 | east sidewalk |
| > 63.9 | lawn, low shovelled bank |

Plan sketch (not to scale):

```
 z
 ^          x=-74   -56                     -36  facade  7.5  36        48.5  54.5 58 61.5
 |                                               [ main block, entrances 0 1 2 3 ]
 0  ........[bin pad]|..........................front lawn....[porch 2]...........\  |    |
-3.35        |      | sidewalk ==============================================#=====\=#   |  street
-5.0   TURN  |  curb ----------------------------------------------------------)  ¦    |
       AREA  |      |  courtyard drive 5.5 m  (truck ->, car ->)  inlets o     )  ¦    |
-10.5  18x16 |  curb -----------------------[pocket A][pocket B]--------------)  ¦    |
-15.75 ______|                               bays 2.5x5          [lawn car]  /#===/#   |
                                                                       south fillet R6 |
   route: street W sidewalk (from z=-45) -> dropped-curb crossing of the mouth -> frontage
          sidewalk west -> porch path at x=7.5 -> 2 risers -> landing 0.45 -> door
```

Dimensions of the route to entrance_2 (x = 7.5):

- The pedestrian walks 34 m north along the west sidewalk (x = 51.4). They cross the 7 m drive mouth at the sidewalk line, where dropped curbs stand 0.015 m above the gutter. Each dropped-curb line is laid square to the walking line, with a 0.6 m flat landing either side and a 6 m parallel ramp (about 2.6 %, at most 3.7 % on the mesh). Then they walk 44 m west along the frontage sidewalk at z = −3.95, and 0.6 m north up the porch path.
- The porch has 2 risers of about 0.13 m and a 0.35 m tread. The landing is 1.5 × 2.6 m at the door sill (0.45 m). The canopy is 2.9 m wide, projects to 2.05 m and has its underside at 2.65 m, carried by two steel posts on their own footings just outside the steps. Beside the porch are the entrance light, a bench, a concrete litter urn and an intercom. Pram rails added in the 2000s run up the right side of the steps (S13, S14).
- The car enters northbound in the east lane and turns left (R 5.5) into the inbound lane, z = −6.4. It drives west and turns left (R 5.0) nose-in to bay A0.
- The refuse truck comes southbound in the west lane. It turns right around the north fillet (centreline R 7.95, inner edge 6.25 m from the fillet centre against the curb at 6.0) and drives west along z = −6.95 to the turning area. There it makes a three-point turn: forward left R 7.4, reverse R 7.4. It loads from the pad and leaves east, then turns left (R 9) northbound.
- Fire access is the full drive, curb to curb, 5.0–10.5 m from the facade.

## 3. What was built

Files: `src/geometry/street.h`, `street_plan.cpp` (plan, analytic heights, layout records), `street_build.cpp` (geometry, lights), the street integration in `scenery.cpp`, bays and the bin pad in `scenery_life.cpp`, additive fields in `scenery_parts.h`, `shaders/street_mat.hlsli` (painted metal, snow kinds), `tools/streettest.cpp` with `[test.streettest]`, and in `data/scene.cfg` the sections `[street]`, `[view.street_*]` and `street_porch = 2` in `[block.main]`.

The plan and its geometry follow §2: 1,834 curb stones (54 dropped, 104 settled), sidewalks, 19 storm inlets at the gutter low points, 8 concrete lamp poles (4 lit DRL), 30 snow stores, puddles, asphalt patches, the bin pad, the turning area, 7 bays, and the porch with its canopy, light, intercom, bench, urn and pram rails. The street adds 93,077 vertices and 58,259 triangles.

Changes in this session (resumed at 19:35) that fix the layoutcheck findings:

| Finding | Cause | Fix |
|---|---|---|
| Walk route blocked at s ≈ 88.85 m, 0.75 m step at (7.50, 1.20, 0.00) | The route ended on the facade plane (z = 0). block_gen's plinth face is an upward ledge at y = 1.2 m between z −0.01 and 0.04, and it runs across the stair-tower door recess (geometry-track defect, §6). | The route ends on the threshold 8 cm in front of the facade plane (`[street] route_door_out`). |
| Accessible longitudinal slope 5.9 %, cross slope 2.8 % | The 3.5 m ramp falls 0.155 m (4.4 %), plus the sidewalk's own grade. The dropped-curb core followed the diagonal fillet curb, which tilted the ramp sideways. | Each core is laid square to the walking line through the curb face at the sidewalk centre, with 0.6 m landings (`crossing_landing`) and 6 m ramps (`crossing_ramp`). Measured on the mesh: 3.7 % longitudinal, 2.3 % cross. |
| Car swept width 2.20 m (turns need 2.28–2.64 m) | The band ignored off-tracking. | The car band is 2.7 m (1.611 + 0.63 off-tracking at R 5 + 2 × 0.2, `car_swept_width`). To let that band clear the pocket's west curb, pocket A is 8 m long and its end bay A0 is 3.0 m wide; end stalls beside a curb are commonly widened. |
| Refuse truck 3.4 m (turns need 3.58–3.69 m) | Same cause. | The band is 3.8 m on the turning records (`truck_swept_width`). The exit is split: `refuse_truck_out` (drive and left turn at 3.8 m, arc ending 0.1 m inside the east curb) and `refuse_truck_out_north` (straight in the northbound lane at 3.0 m, `truck_straight_width`), because a 3.8 m band does not fit a 3.5 m lane on a straight. |
| porch_bench and porch_litter_bin "unsupported" | The boxes stood at y = 0, under the raised front lawn (+0.07), so the support rays started below the ground. | BuildStreet seats furniture boxes on the ground grid. The box heights now match the geometry (bench 0.94 m, urn 0.59 m). |
| porch_bench, porch_litter_bin and porch_landing_clearance "outside every room" | layoutcheck has no outdoor notion (§7). | Not fixable from the street files. The records are kept as they are (`furniture`, `clearance`), so support and clearance still check them. |
| QA S-4: no ramp or pram rails | Rails existed but were sized by guess. | The rails are resized to S13/S14 (2 × 200 mm channels, 300 mm gap, tie strips). The canopy posts moved onto footings outside the steps (55 mm clear of the rails). The accessible route ends at the rail foot. A true ramp is not period-correct (S14). |

`[view.street_bins]` was aimed away from the pad. It now looks west at the pad from the turning area.

## 4. Verification (build-street, RelWithDebInfo, SW_DEV_STUBS=OFF, MSVC /W4)

- Build: 0 warnings in the street files. A temporary diagnostic using `getenv` raised C4996 and was removed before the final build.
- `python -I tools/run_tests.py build-street`: 9 of 11 pass. streettest 84/84, scenerytest, propstest, treetest, squaretest, aotest, scenetracktest, directortest and interiortest all pass.
  - geomtest fails only on `light_invalid`: lights 20 and 21 at y ≈ 20 (the interior flat) use flicker channel 4.0. That belongs to the interior track.
  - layoutcheck fails only on the 3 `box.containment` rows for the outdoor porch boxes (§7). Every other row passes or warns: support, clearance, path.envelope, path.steps, path.slope and path.turning are all `ok` over 9 paths and 119 boxes, and the self-test passes.
  - Walk route: risers of 129 and 128 mm. Two warnings say "segment shorter than 1 cm"; they are the vertical riser segments and are intended.
- `python -I tools/ci/check_pr.py --track street --head WORKTREE`: 39 problems, all ownership flags on other tracks' uncommitted files in the shared tree (interior, qa, coordinator, `[render]`, `[view.qa_*]`, `[view.interior_*]`). No street-owned file or section is flagged.
- Captures, 1280×720 with 5 warm-up frames, all in `review/street/`:
  - Views: `view_{sidewalk,entry,parking,bins,porch,overview,entrance_approach}.png`.
  - Director shots: `shot0..4.png` at shot-local times 7, 5.5, 10.5, 5.5 and 8 s.
  - All were looked at. Porch: pram rails on the right of the steps, posts beside the steps, bench and urn on the lawn. Sidewalk and entry: raised sidewalk, curbs, lawn strip with banks and DRL lamps. Parking: nose-in pocket with the drive beyond. Overview: the street, mouth fillets and frontage. The five shots are unchanged in framing and nothing breaks them.

## 5. Timing (RTX 5070, 1280×720, build-street, 4 sampled frames)

| Capture | Shadow GPU | Scene GPU | Transparent GPU | All passes GPU |
|---|---:|---:|---:|---:|
| view entrance_approach (baseline before the street: scene 0.629, total 0.907) | 0.255 | 0.684 | 0.000 | 1.032 |
| shot 0, 7 s | 0.209 | 1.012 | 0.013 | 1.344 |
| shot 1, 5.5 s | 0.211 | 0.512 | 0.000 | 0.843 |
| shot 2, 10.5 s | 0.216 | 0.693 | 0.034 | 1.029 |
| shot 3, 5.5 s | 0.383 | 0.690 | 0.000 | 1.161 |
| shot 4, 8 s | 0.214 | 0.916 | 0.017 | 1.258 |

The whole scene has 1,195,739 vertices, 840,580 triangles and 32 lights (interior included); BuildScene takes 3.2–3.9 s. Every shot is below the QA budget of 2.2 ms.

## 6. Known gaps

- **Door recess (geometry track, `block_gen.cpp` StairTower):** the plinth face crosses the entrance door recess as a concrete wall up to 1.2 m. It is clearly visible in `view_porch.png`: the lower part of the doorway is solid. streettest already reports it as a warning, and the walk route stops 8 cm short of it.
- The accessible route ends at the foot of the pram rails. No level route reaches the door, which is period-correct (S14).
- The asphalt texture shows white dashed lines on the courtyard drive (`view_entry.png`). Soviet courtyard drives were unmarked. This belongs to the shading or textures track.
- The bin enclosure is unlit and reads only as a dark mass at dusk (`view_bins.png`).
- ~~Courtyard-life cars are low-poly boxes at walking height.~~ Replaced by real models (§11, 2026-12-19); scanned paint is Phase B.
- The turning radii of the GAZ-53A and VAZ-2101 are still derived, not sourced (S6, S7).
- ~~**Exposed verge steps (§8)**~~ **closed 2026-12-18 (claude-2):** every ground height step now has a vertical
  soil skirt from the higher ground edge down to the lower one (`scenery.cpp` `Ground::Skirts`). `scenerytest
  --strict-seams` reports 0 exposed runs, 0 slits and 0 open joints; only `seam_height` fails, by design (§8).

## 7. Contract requests (coordinator)

1. **Outdoor boxes in layoutcheck.** layoutcheck has no outdoor flag. Every `furniture`, `appliance`, `fixture` and `clearance` box is checked for containment against the union of `room` boxes once any room exists, and outdoor furniture fits none of the site kinds (`parking_bay`, `bin_area`, `snow_store`, `play_area`). The smallest data-only fix is in QA's `data/realism_limits.cfg`: change `[containment] exempt` to `exempt = door_frame, door_leaf, door_hinges, door_handle, window_board, sill_board, windowsill, porch_`. Support (now passing) and clearance checks still apply to these boxes. I tested this on a scratch copy of the limits file (`layoutcheck --limits <copy>`): layoutcheck then passes, with 0 failing checks over 119 boxes and 9 paths. Alternatives: an `outdoor_` name prefix, or a new kind in `interfaces.h`.
2. **block_gen plinth face across the door recess** (geometry track), as in §6.
3. **Interior lights 20 and 21** use flicker channel 4.0, which geomtest rejects (interior track).

## 8. Ground seams and what hides the height steps (2026-12-18, `scenerytest`)

The ground grid's seam check was written by codex for the QA send-back on the scenery report; the step-cover check
was added by claude-2 (coordinator) on top of it. Both run inside `scenerytest` (this track's tool).

- **Seams** (codex): every requested verge and street border is compared with the ground edges on both sides at
  1 mm. 113 seams, 3,448 spans: 0 missing or off-line, 0 T-junctions, 0 missing corners. A planted 5 mm sideways
  gap and a 5 mm rise are both caught. The ground is not continuous in height: 482 spans step by more than 1 mm,
  worst 81.33 mm (z = 15, the back verge of the main block). That is by design (raised verges, ground lowered under
  slabs), as long as something solid stands over each step.
- **Step cover** (new): checks that claim. The 308 distinct step spans (278 m) are sampled every 2 mm. A sample is
  covered when a vertical line through it meets a non-ground scenery surface at or above the step's higher side, on a
  solid that reaches below the lower side (solids = triangles welded by position, so one curb stone is one solid).
  Self-check: removing the stone over a fully covered 1 m step must show it as exposed (it does: 920 mm).
- **Result on `main` fb74d29:** 96 % of the samples are under a solid. The rest:
  - **Slits, 6.53 m in total, up to 6 mm wide:** the short curb returns at the verge ends sit at `hl + 0.075`, so
    their inner face is on the step line rather than over it, and their ±0.01 rad yaw opens a wedge of up to about
    5 mm along half of each stone.
  - **209 open joints ≤ 40 mm:** the 12 mm joints between stones and similar.
  - **12 exposed runs, 48 to 487 mm:** tipped stones (5 % of stones are sunk 3 to 6 cm and tilted toward the asphalt,
    so their top drops below the verge at the line: 50 to 487 mm on the back verges, z = 15 and z = 80, and 84 mm on
    the main block's x = −36 return) and cracked
    stones (the halves open about 5 cm, 48 to 54 mm on the far block's front verge, z = 98, whose comment in
    `CurbRun` says they still cover the step). Two runs of about 22 cm on the street edge near (50.3, −10.8) and
    (52.5, −12.2) step only 9 to 11 mm.
- **What the player saw there:** the raised verge had no vertical face, so where nothing stood over the step you
  looked under the verge into empty space (back-face culled), a dark or sky-coloured slot up to 7.6 cm tall.

### 8.1 The fix: ground skirts (2026-12-18, claude-2, branch `street/verge-skirt`)

- **What was built.** `Ground::Skirts` (`scenery.cpp`) walks every interior edge of the ground grid once, right after
  the grid is built. Wherever the two cells on either side have different classes (verge, lawn, asphalt) and their
  cached vertices differ in height by 0.5 mm or more, it emits a vertical face from the higher side's edge down to the
  lower side's edge. The face uses the very same grid vertices (looked up in the grid's vertex cache), so it meets
  both ground edges exactly: no T-junctions, no overlap, no new seam. Neighbouring edges of a run share skirt
  vertices, so a verge edge is one welded strip. Where the two sides swap which is higher along one edge, the edge
  splits at the crossing into two triangles facing opposite ways. The normal faces the lower side, the tangent frame
  follows `AxesFor` (T = right as seen from outside, B = +Y), and uv is metres along the face. The material is soil
  (`MAT_DIRT`, S15) or, under a higher asphalt edge, `MAT_ASPHALT`. Being vertical, the shader puts no snow on it.
  Tipped, cracked and returned curb stones are unchanged (intended realism); they now dress a closed edge.
- **Cost:** 622 triangles and 682 vertices, 282.8 m of skirt, 16.96 m² (mean height 6 cm). 14 of the triangles are
  asphalt. Ground grid unchanged (54,372 triangles).
- **The check's rule, extended honestly.** A single vertical quad never satisfied the old rule, which needs a surface
  *over* the step (vertical faces have no height at a point). The crack is the vertical gap between two ground edges
  on one line, so `scenerytest` now also accepts a **wall**: vertical non-ground faces lying in the crack (within
  1 mm of the step line) whose height spans, merged, reach from the lower ground edge up to the higher one at that
  sample with no gap larger than 1 mm. A face beside the line, or one that stops short of either edge, does not
  count. A face that fills the crack edge to edge closes it from every viewpoint, so this is the same claim the
  over-rule makes, for the case where the cover sits in the crack instead of on top of it. The stones are still
  measured on their own (walls off), so the skirt's share stays visible and a regression in the curbs still shows.
  `GroundEnd` now also stops at the first vertex whose normal is not up (the ground is a height field), so the
  skirts, which share the ground's materials, are never taken for ground by the seam check.
- **Self-check:** the mutation now removes everything that hides the middle of the longest covered step (the stone
  over it and the skirt in it) and must report an exposed run: 2 solids removed at (−45.00, 0, 80.50), 924 mm
  exposed (caught).
- **Result** (`./build-verge/scenerytest.exe --strict-seams`, before → after):

```
before:  step cover: 308 step spans, 278.1 m, sampled every 2 mm; 5334 of 139115 samples not under a solid
           slits (a solid within 6 mm across the line): 6.53 m, widest 6.0 mm at (-36.00, 0.00, 13.09)
           open joints (<= 40 mm along the line): 209, longest 40 mm; exposed runs: 12
         FAIL step_exposed 12; FAIL seam_height 482
after:   step cover: 308 step spans, 278.1 m, sampled every 2 mm; 0 of 139115 samples neither under a solid nor walled
           stones alone (no walls): 5334 samples open, slits 6.53 m, 209 open joints, 12 exposed runs (longest 487 mm)
           slits (a solid within 6 mm across the line): 0.00 m, widest 0.0 mm at (0.00, 0.00, 0.00)
           open joints (<= 40 mm along the line): 0, longest 0 mm; exposed runs: 0
         step cover mutation: without the 2 solid(s) hiding (-45.00, 0.00, 80.50) the 1.00 m step shows 1 exposed run(s), 924 mm (caught)
         FAIL seam_height 482 (by design: the ground mesh itself still steps; the skirt is not ground)
```

- **Registered test:** `scenerytest` passes; `--strict-seams` fails only on `seam_height`, which stays by design.
- **Captures:** `lookdiff.py` against `review/perf/variants/main24` (1600×900, 5 warm-up frames), in
  `review/street/verge_look/` of the shared tree. Max channel difference (0 to 255) and changed pixels:
  street_porch 1 / 0.0005 %, entrance_approach 1 / 0.0002 %, street_overview 25 / 0.0068 % (24 pixels over 2),
  shot0 t7 1 / 0.0008 %, shot3 t5.5 1 / 0.0001 %. The only real change is in street_overview at about
  (1054, 717): a light see-through speck at the end of the south mouth fillet's curb is now the soil face. The
  ±1 differences are noise. The hero shots are unchanged, as expected: the skirt sits inside the curb line.
  Close-ups at 0.75 m eye height (`closeup/*_{base,verge}.png`, `--camera`):
  - `far_back` (eye −10.75, 0.75, 78.9 looking at the tipped stone at (−10.99, 0, 80.00)): before, a grey wedge
    behind the tipped stone's top where you saw under the verge; after, a strip of brown, gritty soil behind it.
  - `main_return` (eye −37.1, 0.75, 13.05, at the x = −36 return): before, a blue-grey, fog-coloured slot between
    two stones about 5 cm tall; after, soil in the joint.
  - `far_front` (eye −10.0, 0.75, 99.1, at the cracked stone at (−10.02, 0, 98.00)): before, a bright grey gap
    between the cracked halves where the view went right through; after, the soil face, dark in the facade's
    shadow like the ground around it.

## 9. Puddle planes for mirrored puddles (2026-12-18, claude-3, branch `street/puddle-planes`)

**What.** The street half of the PPR contract (`docs/design/puddles-ppr.md`, "Contract settled"). `StreetBuilder::Puddles`
now builds one `SceneGeometry::PuddlePlane` per water dip, pushes it into `scene.puddles`, and draws the water disc from
that same record: centre `{c.x, DriveY + 0.55 · depth, c.z}`, radius `0.8 · r`. Neither the mesh nor the record can
drift from the other. `StreetPlan::Dip` carries the id. `FinishStreetPlan` names the `[street] puddles` entries
`puddle_1..n` in list order, and the west-gutter dip `street_gutter`. The listed puddle nearest the `entrance_2` door is
renamed `entrance_2_approach`; with the shipped config that is the first entry, (10.80, −0.010, −6.60), r 1.20 m, 7.42 m
from the door. The ids change only when `data/scene.cfg` changes. The active disc is not chosen here, and `[ppr] plane`
stays empty. Nothing reads `scene.puddles` while `[ppr] enabled = 0`, and the water mesh gets the same numbers as
before (the same expression, now taken from the record), so no pixel should change. I did not run the GPU: the
coordinator runs the byte-identical check.

**Checks.** The new `streettest` section 11 runs on the full `BuildScene` mesh:
- one plane per water dip (5 of 5);
- every water vertex (`MAT_SNOW`, snow kind 2) inside exactly one plane;
- per plane: every water vertex at exactly `center.y` (float `==`), rim vertices within 1e-4 m of `radius`, and the
  fan's centroid within 1 mm of the centre;
- ids non-empty, `[a-z0-9_]` and unique;
- the record identical (id, radius, centre bits) in the second build of section 10;
- `entrance_2_approach` present exactly once, and the water disc nearest the door.

Results: `streettest` 95 checks, 0 failed. `build-puddle-planes` 0 warnings. `run_tests` 19/19.

**Mutation self-check** (local edits to the record only, reverted, then rebuilt):
- `radius * 0.9f`: 2 failures ("water vertex outside every PuddlePlane: 200", "radius is not the visible water rim").
- `center.y + 0.001f`: 1 failure ("centre.y is not the water mesh level: entrance_2_approach").

**Sources** (gate 3 pass, 2026-12-18):
- Lagarde, *Water drop 3b – physically based wet surfaces*: https://seblagarde.wordpress.com/2013/04/14/water-drop-3b-physically-based-wet-surfaces/. A puddle thick enough to cover the ground is flat water: a flat normal and full water gloss, a perfect reflection. So each `PuddlePlane` stores one exact float level (the water surface the mesh was built at) and not a fitted slope, and streettest checks that level against the built mesh with no tolerance.
- Cichocki, *Optimized pixel-projected reflections for planar reflectors*, SIGGRAPH 2017 Advances: https://advances.realtimerendering.com/s2017/PixelProjectedReflectionsAC_v_1.92_withNotes.pdf. Projection needs an analytic reflector (a plane, plus bounds to clip it), not the mesh. So the record is a disc (centre, radius, level, id) the engine can test analytically, and streettest proves the disc covers the built water (rim within 0.1 mm, centroid within 1 mm). A disc that drifted from the mesh would reflect onto dry asphalt or leave water unreflected.

**Task log:** 2026-12-18 12:01 CT · claude-3 · street · PuddlePlane per water disc from the mesh's own record, readable stable
ids (`entrance_2_approach`), streettest §11 · 95/95 checks, run_tests 19/19, radius and level mutations both caught

## 10. Puddles up close: settled bowls, a smooth shoreline, the road under the water (2026-12-18, claude-3, branch `street/puddle-closeup`)

**Problem** (owner sign-off pack, `review/owner-signoff-2026-12-18/ppr-walk`, frames 10-23): the hero puddle's edge was a
polygon, and from frame 17 the water was an even, textureless near-black patch. Measuring it (streettest probe, 16 rays)
showed two causes, not one. (1) The edge you saw was partly the 20-gon water disc and partly the 1 m ground grid cutting
the water: on the uphill side of the drive's cross-fall the meshed ground stood up to 28 mm above the water inside the
disc, so straight 1 m triangle edges drew the shore. (2) On the downhill side the analytic dip never rose back to the
water level (rays 248-293 deg found no shore within 2 r): physically the water would drain, and the disc's edge floated
over lower ground. A finer disc alone would have fixed neither.

**Sources** (gate: before the code):
- FAA PAVEAIR, *Depression* (asphalt distress): https://faapaveair.faa.gov/Help/Documents/description38.htm. A
  depression is a local area slightly lower than the pavement around it, from settlement; light ones go unnoticed until
  rain fills them and form a "birdbath". So a water dip is a settled bowl that holds water, and the water level must
  stay below the bowl's lowest rim (otherwise it drains). Same text on the Indiana DOT PCI pages:
  https://www.in.gov/indot/div/aviation/pavement-inspection%5Cpci-review%5Cdistresses-ac%5Cdepression.html
- ASBA, *Birdbaths* (rev. 2023): https://cdn.ymaws.com/sportsbuilders.org/resource/resmgr/position_papers/position_tennis/revised-2023/birdbaths%2C_rev_2023.pdf.
  A birdbath is standing water over 2 mm deep after drainage stops: real ones are millimetres to a few centimetres
  deep. Ours fill 55 % of a 3-4.5 cm bowl at most (8-20 mm), capped 3 mm under the spill height.
- Fresnel at normal incidence, R = ((n - 1) / (n + 1))^2 with n = 1.33 for water: 0.020
  (https://en.wikipedia.org/wiki/Fresnel_equations, https://en.wikipedia.org/wiki/Optical_properties_of_water_and_ice).
  Looking down at a puddle, 2 % is reflected and ~98 % reaches the bottom, so the bottom must be drawn: the water is
  a 2 % coat over the dip's own asphalt, not an opaque black.
- Lekner & Dorf, *Why some things are darker when wet*, Applied Optics 27(7), 1988
  (https://opg.optica.org/abstract.cfm?URI=ao-27-7-1278, PDF https://www.wgtn.ac.nz/scps/staff/pdf/darkerwhenwet.pdf):
  light scattered by the bottom is partly totally internally reflected at the water-air surface and absorbed on the
  next bounce, so a submerged rough surface keeps its texture but is darker. Their model gives about 0.4 x for an
  albedo-0.1 surface. We use the factors the road's own procedural puddles already use (weathering.hlsli: wet x0.62,
  standing water x0.35), so the two kinds of puddle match; that is darker than Lekner-Dorf's single-layer estimate,
  which leaves the reflection dominant at night.
- Night puddle photography (digital-photography-school, *Using rain puddles to create unique reflection photos*:
  https://digital-photography-school.com/using-rain-puddles-to-create-unique-reflection-photos/; Markus Hagner,
  *How to use rain puddle reflections*: https://markus-hagner-photography.com/how-to-use-rain-puddle-reflections-for-creative-street-photography/):
  shallow puddles show the ground through the water (cameras even focus on it), dark asphalt makes the reflection the
  brightest thing in the frame, and shallow flat-bottomed puddles give the cleanest reflections. That is the target:
  the reflection reads first and the asphalt grain continues under it.

**What changed:**
- `street.h` / `street_plan.cpp`: a water dip is a settled **bowl** with a natural outline. Its radius follows
  `PuddleShape` (harmonics k = 2..4, amplitudes 5-10 %, 3-6 %, 1.5-3.5 %, seeded by splitmix64 from the centre's
  bits). Toward its centre the bowl also loses the road's fall (`DipDrop`: `(design - designC) (1 - q)^2`), so its
  floor is level and it holds water on the cross-fall. `FinishStreetPlan` sets the water `level` to 55 % of the depth
  or 3 mm below the spill height (the lowest of the highest ground along 360 rays), whichever is lower, and samples the
  water's hidden rim (where the bowl is 1.5 mm above the water) at 2048 angles; `Dip::RimR` interpolates them.
- `street_build.cpp` `Puddles`: the water is a fan out to that rim, with `PolarSegments(rim, 0.5 mm)` vertices
  (120-176 per puddle, measured chord error 0.48-0.50 mm). PuddlePlane radius = the farthest stored rim vertex.
- `scenery.cpp` `Ground::FineBowls`: asphalt cells over a bowl are cut into 5 cm cells. Inside q < 0.6 the height is
  exactly `StreetPlan::DriveY` (the function the level and rim came from); from q > 0.95 it is the coarse cell's own
  two triangles, blended between. Coarse cells beside them are fanned from their centre through the shared fine
  vertices. The centre lies on the diagonal, so each fan triangle lies in the plane of one of the cell's two
  triangles: the same surface, no T-junction. Skirts on class seams split at the same points.
- `street_mat.hlsli` kind 2: the base layer is the road's asphalt scan sampled at the same world xz (the road's uv
  is world xz, 3 m tile), with the road's macro variation, x0.35 for standing water. ApplyWetness then applies the wet
  x0.62 as on the road (Porosity(MAT_SNOW) = Porosity(MAT_ASPHALT) = 1). The still-water coat, StillWater and
  PprWaterWeight are unchanged.
- No damp margin (optional item 4): the bowl's ground near the shore is the road's asphalt, which ApplyWetness
  already darkens as wet.

**Verification:**
- streettest §11, new checks per puddle: every rim vertex on `RimR` (1e-4 m); chord error <= 0.5 mm; the meshed
  ground (or a curb stone) at least 0.5 mm above the water at every rim vertex and chord midpoint (no floating edge,
  no drain); **the meshed shoreline along 720 rays within 2 mm of the bowl's analytic contour** wherever that is on the
  carriageway (the 1 m grid was off by up to 0.3 m); radius = farthest rim vertex. Results: hero 164 rim vertices,
  chord 0.497 mm, rim 1.5 mm under, shore 1.24 mm; worst over the five puddles: shore 1.99 mm (street_gutter), chord
  0.500 mm (puddle_3). 99/99 checks.
- scenerytest: 0 T-junctions, 0 missing seams (was 712 T-junctions before the transition fans). Asphalt triangles
  14,379 -> 99,939 (+85.6k over five bowls); seam spans 3448 -> 4320 and height steps 482 -> 610 only because the
  split edges count as more spans; the step-cover check passes.
- Before/after (main 8b352e4 vs this branch, `--ppr entrance_2_approach --time 10.5`, 1600 x 900): walk frames
  10, 17, 21, 23 (`review/puddle-closeup/sheet_walk.png`), a second angle from the west and a low 0.55 m eye
  (`sheet_angles.png`). The rim is a smooth, lobed curve at every distance; the cracks and aggregate run on under the
  water; the reflection is unchanged where PPR has a source.
- Timing (perfab, 3840 x 2160, 5 interleaved idle-gated runs, `--ppr entrance_2_approach`, medians of "passes
  total"): street_overview 7.196 -> 7.179 ms, entrance_approach 6.200 -> 6.139 ms, street_parking 6.572 -> 6.318 ms.
  All three deltas (-0.02 to -0.25 ms) are inside the run spread (0.34-0.67 ms): no measurable cost for the +85.6k
  triangles. Raw: `review/puddle-closeup/perf_ab.json`.
- Mutation self-check (each applied alone, rebuilt, reverted): rim rise -2 mm -> "water rim not under the ground"
  (-2.01 mm); fan for 4 mm chords -> "chord error over 0.5 mm" (60 vertices, 3.70 mm); no fine ground -> "rim not
  under the ground" and "meshed shoreline off ... 272.5 mm"; PuddlePlane radius x0.99 -> "water vertex outside every
  PuddlePlane: 54" and "radius is not the fan's farthest vertex". All caught.
- Misses: the hero puddle is smaller. The spill cap lowers its level by 5 mm (-0.0100 -> -0.0151) and the visible
  water reaches 0.6-1.0 m from the centre (the old disc drew 1.2 m, part of it hidden by the ground). Up close, the
  water reads as dark wet asphalt with a faint reflection where PPR falls back to the sky, not as a black hole; whether
  the owner wants it darker is a look decision (the x0.35 factor).

**Task log:** 2026-12-18 6:40 PM CT · claude-3 · street · puddles up close: settled level-floored bowls with natural
lobed outlines, 5 cm ground over them (watertight fans), hidden chord-bounded water rim, wet asphalt under the water ·
streettest 99/99 (meshed shore within 2 mm of the contour), scenerytest 0 T-junctions, run_tests 20/20

## 11. Parked cars as real models (2026-12-19, claude-2 street subagent, branch `street/car-models`)

The owner judged the parked cars "very subpar": lofted boxes, flat paint, procedural rust and snow blotches. Phase A
replaces their geometry. Phase B (scanned paint) waits on the texture contract (`coordinator/texsets`).

### 11.1 Sources (C1-C10)

| # | Source | Used for |
|---|---|---|
| C1 | ru.wikipedia, ВАЗ-2101: https://ru.wikipedia.org/wiki/ВАЗ-2101 (and the en article) | 4073 × 1611 × 1382 mm, wheelbase 2424, track 1349 / 1305, clearance 170. Grille of 9 vertical bars, white front turn lamps, bumper overriders. vehiclesizes.com and car-info.com give 1440 mm height (that is the 2106); the factory figure is used. |
| C2 | ru.wikipedia, Москвич-412: https://ru.wikipedia.org/wiki/Москвич-412 ; https://en.wikipedia.org/wiki/Moskvitch_412 | 4250 × 1550 × 1480 mm, wheelbase 2400, track 1270 / 1270, clearance 173. Rectangular headlamps from 1969, egg-crate grille with wide low cells, horizontal tail lamps, triangular turn lamps on small fins. en.wikipedia gives a 4115 mm length; the ru figure is used. |
| C3 | ru.wikipedia, ГАЗ-24: https://ru.wikipedia.org/wiki/ГАЗ-24 ; https://en.wikipedia.org/wiki/GAZ-24 | 4735 × 1800 × 1490 mm, wheelbase 2800, track 1470 / 1420, clearance 180. "Baleen" grille, twin round headlamps, vertical tail lamps. |
| C4 | techinsider.ru, Soviet tyre prices: https://www.techinsider.ru/vehicles/1616189-chernoe-zoloto-skolko-stoili-avtomobilnye-shiny-v-sssr/ | Zhiguli 6.15-13 and 155-13, Moskvich 6.45-13, Volga 7.35-14. |
| C5 | kolesa.ru, VAZ factory tyres: https://www.kolesa.ru/article/po-sledam-pirelli-i-michelin-istorija-shtatnyh-shin-avtomobilej-vaz-2015-11-28 | 2101 tyre 155 mm wide on 13". Radii are derived: 155/82R13 = 0.292 m, 6.45-13 as 165/80R13 = 0.297 m, 7.35-14 as 185/80R14 = 0.326 m. |
| C6 | kolesa.ru, Moskvich wheels and tyres: https://www.kolesa.ru/article/koljosa-strany-sovetov-vo-chto-obuvalis-moskvichi-2015-10-17 | 412 (1970-78) on 6.45-13. |
| C7 | kolesa.ru, VAZ factory wheels: https://www.kolesa.ru/article/koljosa-strany-sovetov-chast-pervaja-zavodskie-diski-avtomobilej-vaz_-2015-09-23 | 4.5J13, eight oval vents, chrome hubcap, silver or grey-white paint. |
| C8 | techinsider.ru, Soviet car colours: https://www.techinsider.ru/vehicles/1660957-v-kakie-cveta-krasili-avtomobili-v-sssr-ili-chto-skryvayut-cherno-belye-foto/ | Paint palettes. White was unpopular because rust shows on it. Volgas came in black, beige, grey, light blue or green. |
| C9 | kolesa.ru, Soviet number plates: https://www.kolesa.ru/article/chyornye-belye-vyezdnye-i-dazhe-s-latinitsej-sovetskie-avtonomera-ot-50-h-do-80-h | 1959 standard: black plates, single-line front, two-line rear (white plates only from 1980). Plates are blank, with no characters, logos or badges. |
| C10 | Za Rulem, "Legenda o metallike": https://www.zr.ru/content/articles/5084-legenda_o_metallike/ ; GOST 23640-79 (enamel ML-197): https://dnaop.com/html/74966/doc-%D0%93%D0%9E%D0%A1%D0%A2_23640-79 ; GOST 20481-80 (ML-1110): https://dnaop.com/html/73383/doc-%D0%93%D0%9E%D0%A1%D0%A2_20481-80 | Soviet factories painted cars for about forty years mainly with ML (melamine-alkyd) enamels: one hard, glossy pigmented layer, no clear coat. So the paint is one sharp lobe, chalking duller with age, and no coat lobe is needed (§11.7). |

Not found as figures, so estimated from photos (Wikimedia Commons category pages): the split of the overhangs (VAZ
front 0.80 m), the heights of the belt, shoulder and bonnet, and the glasshouse plan. The scene has no truck model, so no
GAZ-53 was built.

### 11.2 Inventory (`[life] cars = 7`, seed 1977; `cartest` prints it)

| car | model | state | where |
|---|---|---|---|
| 0 | GAZ-24 | wreck on cinder blocks, a wheel lying beside it | drive-lane slot (westmost) |
| 1 | Moskvich-412 | parked | bay A1 (19.25, −13.0), nose-in |
| 2 | VAZ-2101 | flat front-left tyre | bay A2 |
| 3 | GAZ-24 | parked | bay B0 (29.25, −13.0), 0.13 m to spare at each end |
| 4 | VAZ-2101 | parked | bay B1 |
| 5 | Moskvich-412 | snowed in | bay B2 |
| 6 | VAZ-2101 | under a tarpaulin | lawn bay (40.0, −13.2) |

Bay A0 (3.0 m, accessible) stays empty, as on main. A model goes in a bay only with 0.10 m to spare at both ends and
0.15 m at both sides. The GAZ-24 (4.735 m) fits the 5 m pocket bays but not the 4.8 m lawn bay.

### 11.3 What was built (`src/geometry/car_model.{h,cpp}`, called from `Life::Cars` in `scenery_life.cpp`)

- **Body:** one watertight loft of about 110 stations. Each station is a fixed 52-point ring: undertray, the wheelhouse
  wall and roof, the arch lip, sill, a door-bottom slot, the shoulder crease, tumblehome, the top edge, a fender-seam
  slot and the cabin tub. Panel gaps are real 4 mm × 12 mm grooves in the same shell: four stations per transverse cut
  (bonnet front and rear, boot front and rear, four door cuts per side) and 4-point slots along the door bottoms and the
  bonnet and boot sides. Normals are smoothed per material except across crease rows. Wheel arches are circular cut-outs
  with a lip return and a closed wheelhouse. A tub between the dash and the rear seat steps up over the rear wheelhouses
  (the rear seat pan), so no wheel can reach the cabin floor.
- **Glasshouse:** a loft of rounded-rectangle plan loops, from the belt to the crowned roof, with bowed windscreen and
  rear screen. B pillar, A and C pillars and vent-window bars are real. Glass is inset 30 % into a 35 mm frame. The
  reveals are rubber at the screens and chrome on the doors, with drip rails and parked wipers.
- **Interior hint:** seats, rear bench, dash binnacle, steering wheel on the left (USSR LHD), gear lever, mirror and
  visors. It is built only with clear glass (below).
- **Wheels:** each tyre is a revolved profile with bead, sidewall, shoulder and four circumferential grooves. The contact
  patch is flattened onto the ground plane under the wheel, with sidewall bulge, and the body is posed by a plane fit
  through the four contacts. Rims have a dished disc, eight real oval vents (the rusty drum shows through) and a chrome
  hubcap (large on the GAZ). A rusty live rear axle, differential, crossmember, sump, propshaft, exhaust and silencer sit
  underneath. The differential sits at the published ground clearance.
- **Front and rear:** round, twin round or rectangular headlamps (each a reflector bowl, domed lens and chrome bezel),
  grille per model, turn lamps, and tail lamps per model. Chrome bumpers follow the body corners in plan and stop at the
  published width, with overriders and brackets. Blank black 1959-type plates.
- **Trim:** door handles, driver's mirror, side moulding and fuel cap.
- **States:** wreck (no wheels, hubs, blocks, a loose wheel), flat tyre (62 % sidewall deflection, the car leans onto
  it), tarpaulin (draped over the car's own top height field, wavy hem) and snowed in.
- **Snow:** the car's top surfaces are rasterised into a 6 cm height field. Snow is full depth on flat tops and thins
  with slope. Edges are rounded by the distance to the field's drop-offs, and it drifts into concave corners from the
  field's own Laplacian, which piles it at the windscreen base. It is a mesh (`MAT_SNOW` kind 4), not a decal. Every car
  part is `VF_NO_SNOW`, so the shader adds no blotches. Kind 4 in `street_mat.hlsli` is a hook: the snow track's rework
  (`shaders/snow.hlsli`, claude-3) should replace it.
- **Paint data for the shader** (header contract): `windowRect` = colour and roughness, `panelPos.x` = rust exposure
  (sills, arch lips, door bottoms, valances, screen corners), `panelPos.y` = age, `panelSize.x` = panel id,
  `panelSize.y` = 1 (car marker). The car branch in `street_mat.hlsli` has no random chips or streaks. Rust is
  exposure × age, broken by noise, with blistered paint around it, rust runs below the seams, road film by height and a
  fine orange-peel ripple. One panel in three cars is "resprayed" a slightly different shade.

**Glass (needs a contract change).** Clear glass works: `MAT_GLASS + VF_REAL_INTERIOR`, transparent, with the seats
behind it. But geomtest's `glass_bitangent` rule (bitangent +Y) and layoutcheck's window points (any `MAT_GLASS` is a
flat's window, so every bay failed "window ≥ 10 m") treat all glass as building windows. The branch therefore ships
`[street] car_clear_glass = 0`: dark glossy glazing (`MAT_SEALANT`, as the old cars had) and pale glossy lenses, with no
interior built. Request: a vehicle-glass flag in `shader_shared.h`, which geomtest and layoutcheck skip. Then set
`car_clear_glass = 1`.

### 11.4 Verification (build-cars, RelWithDebInfo, MSVC /W4: 0 warnings)

`cartest` (new, `tools/tests.cfg`) builds blocks and scenery as BuildScene does, then checks every car against C1-C6:

| check | result |
|---|---|
| dims (body length, width, height, wheelbase, both tracks, tyre radius and width within 1 %) | pass. Measured on the mesh: every body figure 0.00 % off. Tyre width +0.5 % (sidewall bulge). |
| contact (lowest tyre vertex on the ground within 2 mm) | pass, −0.6 to −1.3 mm |
| wheel-body (no tyre vertex within 10 mm of the shell; tyre top outside it) | pass. 35 mm to the wheelhouse walls. |
| panel gaps (rays across each joint find a 3-5.5 mm groove, at least 8 mm deep) | pass: 4.0 mm × 12-13 mm, 10 of 10 joints per car |
| closed shells (weld 0.1 mm, every edge used twice) | pass: body, tyres, bumpers, plates, trim, running gear |
| winding (geomtest's rule per triangle) / unused vertices | pass / pass |
| bays (at least 0.10 m at the ends and sides) | pass: 6 cars in bays, tightest the GAZ-24 at 0.13 m |
| budget (at most 30k triangles per car) | pass. Max 29,902 (GAZ-24, parked). Averages: VAZ 23.4k, Moskvich 28.1k, GAZ 24.5k. 168,560 for all 7 (main: 13.4k for the whole of courtyard life) |
| seeds, normals | pass |

`python -I tools/run_tests.py build-cars`: 22/22 (layoutcheck pass, 119 boxes, 9 paths). The car code builds the 7 cars in
50 ms. BuildScene grows from 6.78 s to 7.70 s (+0.92 s, mean of 3 runs each against an origin/main build). Most of it is
the light bake and AO over 151k more vertices.

### 11.5 Captures and timing

Captures (shared tree, `review/cars/`, 1600×900, time 10.5): `r1_*` show the rear and low views of the bays (eye 1.7 m and
0.6 m, 2-4 m away), and `r2_*` show front three-quarter views of each model (eye 1.5 m, about 5 m away). Each view has
`_cars` (this branch) and `_cars-before` (origin/main) versions. Variants are in `review/perf/variants/cars` and
`cars-before`.

GPU timing with `perfab.py`, medians of 5 interleaved runs, "passes total" in ms (RTX 5070):

| view | res | main | cars | Δ |
|---|---|---|---|---|
| street_overview | 3840×2160 | 7.203 | 7.374 | +0.17 |
| entrance_approach | 3840×2160 | 6.265 | 6.033 | −0.23 (main's spread 0.41) |
| street_overview | 1600×900 | 2.647 | 2.406 | −0.24 |
| entrance_approach | 1600×900 | 1.956 | 2.060 | +0.10 |

The 1600×900 runs were noisy (spread about 2.3 ms; the gate waited on Xbox Game Bar). Both views stay within the 4 ms
gate on either build. The 168k extra triangles cost at most about 0.2 ms at 4K; the change is within noise
(`review/perf/ab/cars_4k.json`, `cars_900p.json`).

### 11.5.1 Look gate: side by side (`review/street/sidebyside/cars_*.png`)

Each sheet has three panels: the reference slot (left), this branch, and main. The photo slot is empty. Fetching the
Commons images needs the owner's approval (a download), so I matched the reference photos below by their file
descriptions, not by looking at them. To finish the sheets, fetch them into the slot (they are CC0 or CC BY(-SA), with
attribution in the file pages).

| sheet | reference photo | would it pass for a photo? |
|---|---|---|
| `cars_gaz_front` | GAZ-24 on Udaltsova St, Moscow, Jan 2016 (Commons `File:Auto_GAZ-24_Moscow_Udaltsova_Street_Р888ХТ199_2016-01_1452952055.JPG`, CC BY 4.0, Artem Svetlov) | No. The shapes read as a GAZ-24 and a VAZ-2101 at once (proportions, twin lamps, baleen grille, bumpers with overriders), but the surfaces give it away. |
| `cars_mos_front` | `File:Moskvitch_412_front_quarter.jpg` (CC BY-SA 4.0) | No. The Moskvich is recognisable, but its rectangular lamps read as flat white plates. |
| `cars_vaz_front` | `File:Moscow,_VAZ-2101,_2022-06-06.jpg` (CC0) | No. Same giveaways. The "snowed-in" Moskvich has no more snow than the parked cars. |
| `cars_a_low`, `cars_b_low`, `cars_a_pocket` | the same photos, rear and low views | No. The underbody and wheels hold up at 0.6 m, but the paint and the black glass give it away. Main's boxes would not pass either. |

What gives the cars away, nearest first:
1. **Paint:** one flat colour with no clear-coat reflection of the lamps or the lit facade. It reads as clay or
   plastic. Real old enamel shows a coat highlight, dull patches and orange peel. This needs the scanned paint plus a
   coat lobe (Phase B, §11.6).
2. **Glass:** black and opaque, with no cabin silhouette and no reflection of the lit windows. Real windscreens at
   night mirror the facade. This needs the vehicle-glass flag (§11.3).
3. **Snow on the cars:** one smooth, even slab with a crisp rim, the same age on every car. The surface has no grain,
   no crumbly overhang, no wiper or brushed-off marks. The "snowed in" car is not buried. The snow track's material
   (kind 4 hook) and a deeper snowed-in state are needed.
4. **Lamp lenses:** flat discs and plates with no fluting. On the Moskvich the rectangular lamps read as white
   rectangles, not glass over a reflector.
5. **Dirt:** the lower bodies are too clean for a Soviet winter. Real cars carry a grey-white road-salt and spray crust
   up to about 0.5 m, heaviest behind the wheels. The current road film is a faint darkening. It should come from a
   scan or from a spray model shaped by wheel position, not be hand-painted.
6. **Tyres and wheels:** uniform black rubber, with no wear, sidewall lettering or dirt.

Rounds: 2 (r1 rear and low, r2 fronts). Both were captures of the same build; no giveaway has been iterated on yet.

### 11.6 Gaps and Phase B needs

(Written for 00788e1. §11.7 has since done the paint, rust, spray, glass and lamps. No coat lobe is needed, because the cars wore single-stage enamel, C10.)

- **Phase B (scanned paint):** the car's uv is metres of arc length along each loft (u along the car, v around the
  ring), continuous across a panel. With `ScanUv` from the per-car vertex seed, a clear-coat paint set can tile without
  seams across a panel and change from car to car. The car branch then needs:
  - the scan's base colour multiplied by the car's colour (`windowRect.rgb`);
  - `RUSTY_PAINT` (set 10) as the rust/chip layer, masked by `HeightBlend` with `panelPos.x × panelPos.y` (exposure ×
    age), so scanned rust appears only at sills, arch lips, door bottoms and valances;
  - a clear-coat lobe for `MAT_PAINTED_METAL` with `panelSize.y > 0.5` in `MaterialSpecular` (`weathering.hlsli`,
    shading/specular track): coat f0 0.04, coat roughness rising with age, and the coat dropped where it has rusted
    through.
- Vehicle-glass flag (11.3) to turn on clear glass and the interior.
- Far-side panes seen through clear glass would take `ShadeTransparent`'s "seen from inside" branch (nearest indoor
  lamp). This only matters once clear glass is on.
- `meshcheck`'s weld and open-edge analysis sits in an anonymous namespace with its own `main`, so `cartest`
  re-implements it. A shared header (qa) would let both use one copy.
- Chrome is `MAT_METAL` with an albedo override. Lamp lenses are flat, with no fluting. Interior trim is plain plastic.

### 11.7 Paint, glass, spray and lamps with the scans (2026-12-19, second commit on `street/car-models`)

After the coordinator's review of 00788e1 ("shape and surface together", look-gate rule 3). The reference photos are in
`review/street/refphotos/` (with CREDITS.txt), and the sheets are `review/street/sidebyside/cars2_*_ref.png`.

- **Paint** (`street_mat.hlsli` `ShadeCarPaint`): single-stage melamine-alkyd enamel (C10) is one glossy lobe. Its
  roughness goes from 0.10 (sound) to 0.34 (chalked) with age (`scenery_life.cpp`); main used 0.22-0.50, which read
  as clay. **No coat lobe:** `ShadeStreetMaterial` only sets albedo, roughness, metal and normal, and the coat lives in
  `MaterialSpecular` (`weathering.hlsli`, shading-owned). These cars had no clear coat, so none is needed. A polished
  or wet car already gets its film from `ApplyWetness`. No contract change was requested.
- **Rust from the scan:** `rusty_painted_metal` (set 10, 2 m tile) is projected along the car and up the side, with an
  upright per-car variation (`ScanUvFrame(seed, SCAN_UPRIGHT)`), so its streaks run down. Its dark texels (linear
  luminance below about 0.11; the scan's paint sits near 0.13) are the rust. `HeightBlend` reveals them where
  exposure × age asks for it: sills, arch lips, door bottoms, valances. The patch shapes are photographed, and the
  procedural rust, blisters, runs and orange peel are gone. The orange-peel ripple at roughness 0.1 made the paint
  sparkle, and rule 4 forbids it anyway.
- **Road spray:** a spray model shaped by the wheels (`RoadSpray` in `car_model.cpp`). A tyre rolling forward sheds
  slush off the top-rear of its tread. So the plume starts in the wheelhouse and runs back along the lower body behind
  each wheel, thinning with height (0.18-0.66 m) and distance (e-fold 0.85 m). There is a sill band, and the wake
  dusts the rear valance. Each car gets its own amount (wreck 0.45, snowed-in 0.6, others 0.55-1.0). It is encoded in
  `panelSize.x` = panel id + 0.9 × spray (header contract, checked by cartest's new `spray` check). The shader lays it
  as the `asphalt_snow` scan's salt and grit (set 6, 0.8 m tile), filling the scan's hollows first: pale where dry,
  dark wet slush in the lowest 4-25 cm. Tyres carry the same crust in their vertex colour, heaviest on the tread and at
  the contact.
- **Glass:** built and rendered with `car_clear_glass = 1` (variant `review/perf/variants/cars2g`). The cabin, seats
  and steering wheel show through, as in the photos. The default stays 0 until the vehicle-glass flag lands. **Landed 2026-12-19 (coordinator, #58):** every car vertex carries `VF_VEHICLE`, so geomtest and layoutcheck no longer read car glass as a building window, and `car_clear_glass = 1` is the default. cartest's `vehicle` check requires the flag on every car glass vertex and no window flags on any car vertex (mutation: dropping the flag fails cartest `vehicle` and geomtest `glass_bitangent` on 1700 vertices).
- **Lamps:** the headlamp lens is clear glass over the reflector bowl (with clear glass on). The reflector is satin
  (roughness 0.30), because the fluted lens spreads its image. The VAZ-2101 and Moskvich-412 grilles now fill the
  whole front panel, with the headlamps at the ends inside the frame, as in `vaz2101.jpg` and `moskvich412.jpg`. Main
  had a small box between separate lamps. The VAZ grille is a field of thin horizontal chrome slats over the 9
  vertical bars (C1).
- **Snow shape hook:** depth per car is 3-9 cm, 17 cm when snowed in, none on one car in five. The edge has a
  quarter-round profile: full depth almost to the edge, then rounded over it, where main had a long ramp to zero. **An
  overhang was tried and did not work.** One ring of lip nodes past the edge on the 6 cm height-field grid made jagged,
  torn-paper flaps (round r3), so it was reverted (r4). An overhang needs a snow mesh that follows the body's edge
  contour, offset outward and closed underneath, not the top height field. That is for the snow track's rework, or a
  next street step.

Checks:
- `cartest`: PASS, 12 checks including the new `spray` check.
- Triangles: max 28,746 a car with glass off and 29,902 with clear glass and interior (GAZ-24). 173,572 for all seven
  cars with glass off, 180,508 with it on.
- `run_tests build-cars`: 22/22.
- `check_pr`: OK.
- BuildScene and GPU timing are below.

GPU, 4K, `perfab.py` medians of 5 interleaved runs, "passes total" in ms (`review/perf/ab/cars2_4k.json`):

| view | main | cars2 (glass dark) | cars2g (clear glass) |
|---|---|---|---|
| street_overview | 7.193 | 7.551 (+0.36) | 7.479 (+0.29) |
| entrance_approach | 6.312 | 6.345 (+0.03) | 6.628 (+0.32) |

The two texture samples per paint pixel (rust and grit) and the paint branch cost up to about 0.35 ms at 4K. Clear
glass adds 0.01-0.014 ms to the transparent pass. The runs shared the GPU with a Codex render batch, and spreads
reached 3 ms on some variants, so take ±0.3 ms. Every variant stays far below the 4 ms gate at 1600×900 (2.4 ms on
the first commit).

BuildScene (geomtest, 3 runs while Codex was using the CPU): 6.37 / 7.74 / 8.48 s. The median 7.74 s matches the
first commit's 7.70 s, which was +0.92 s over main (budget 1 s). The car changes add no geometry: total car triangles
fell to 173.6k with the flat snow lip gone.

**Look gate, round 2** (sheets `cars2_{gaz_rear,gaz_front,vaz_front,mos_front}_ref.png`: photo, this branch with
clear glass, main). Would it pass for a photo? **No.** The shapes, gloss, glass and grilles now match the photos
closely enough that a viewer reads each model at once.

What gives it away, nearest first:
1. **Snow on the cars:** thin, even, smooth pads that stop at the edges. The GAZ photo has 10-15 cm of soft snow,
   rounded over the edges with an overhang, and snow banked against the wheels. The surface is the kind 4 hook's
   smooth white (snow track), and there is no overhang (above).
2. **Paint reflections:** the gloss mirrors the sky and the street lamps but not nearby cars or facades. The engine
   has no screen-space or planar reflections on opaque surfaces (only PPR on puddles), so a glossy car looks emptier
   than a real one.
3. **Headlamps:** dark rings with a black centre. There is no prismatic flute pattern in the lens and no lit filament
   housing, and at night the satin reflector sees little light.
4. **Uniform colour:** each car is one colour except at rust and spray. The photos show dust, water spots and a
   duller, lighter top where the sun bleaches it.
5. **Spray crust:** hard to see in the night shadow under the cars. The photos are summer (VAZ) and fresh snow (GAZ).
6. **The ground around the cars:** no snow banked at the wheels and no tyre tracks (street snow banks, a separate
   track).

Rounds: 5 in all (r1, r2 shape-only; r3 scans, spray, glass and lip; r4 lip reverted, orange peel removed, spray
fixed; r5 grilles). The overhang did not converge in its two rounds and was stopped, not iterated.

## 12. Snow stores: the plough-cut mound and the slush ring (2026-12-19, claude-3, branch `street/snow-mound`)

Redo of phase A (e1d77b6, rejected by the owner: faceted clods, rectangular chips, drawn grit lines). The geometry here
carries no hand-placed detail. The surface (scans, grit, slush, glints) is in `shaders/snow.hlsli` on `shading/snow`
(shading report).

**References (what each one changed):**
- S-W1 Commons, `Snow_windrows_on_sidewalk.jpg` (Richmond Hill, Ontario, Jan 2026,
  https://commons.wikimedia.org/wiki/File:Snow_windrows_on_sidewalk.jpg): a windrow about 0.8-1 m tall and 1.5 m wide,
  with a near-vertical plough-cut side, a rounded crest and an apron of clods at its foot. This set the cross-section:
  a rounded shoulder plus a straight cut face meeting at a sharp lip, and clods along the foot.
- S-W2 Commons, `Snow_Bank_on_King_Street_Saint_John.jpg` (1935, New Brunswick Museum, public domain,
  https://commons.wikimedia.org/wiki/File:Snow_Bank_on_King_Street_Saint_John.jpg): old banks break into blocks with
  flat faces and sharp edges. This led to faceted clods (flat facets, no smoothing) and sharp breaks in the lip.
- S-W3 Commons, `20260105_Savyolki_district_01.jpg` (Moscow, Jan 2026,
  https://commons.wikimedia.org/wiki/File:20260105_Savyolki_district_01.jpg): a low 0.3-0.4 m curb windrow studded with
  fist-sized grey clods. This set the clod size (4-11 cm) and density (at least 1/m, measured 3.5/m) and confirmed that
  Moscow courtyard banks are greyer on the road side.
- S-W4 Commons, `Russia,_Saint_Petersburg,_Promyshlennaya_street,_5_bld.jpg` (2019-01-30,
  https://commons.wikimedia.org/wiki/File:Russia,_Saint_Petersburg,_Promyshlennaya_street,_5_bld.jpg): brown-grey
  churned slush and lumps at the road edge. This placed the dirt as spray that falls off with distance from the road
  (`exp(-d/0.35 m)`) plus a dirty foot.
- S-W5 Commons, `Car_covered_snow_January_2026.jpg` (Brooklyn) and `Snow_and_shadows.jpg` (Russia, 2019): a roof
  cornice overhanging a few cm, and a courtyard mound's soft back. The car-roof cap waits for phase B (scans plus
  HeightBlend); the soft back is the `Across` shoulder.
- S-W6 Jon Nelson, "Dark lines in melting snow piles", storyofsnow.com (2019,
  https://www.storyofsnow.com/blog1.php/dark-lines-in-melting-snowpiles): as a pile ablates, the dirt stays behind and
  concentrates in lines at each deposition boundary and at convex corners, in small sub-millimetre clusters of road oil
  and tar. This gave the per-plough-pass grit lines (the layer coordinate, 3-6 passes per bank), the Worley specks
  (0.8-3 mm) and the darker lip.
- S-W7 Avalanche Canada glossary, "melt-freeze crust" (https://avalanche.ca/glossary/terms/melt-freeze-crust): a
  sintered, glossier, harder top on the sunny side. This led to the crust weight from the slope and the sun azimuth
  ([sun] 235), with lower roughness and the sun side 20 % lower.
- S-W8 Surrey County Council gritting notes, Edmonton's windrow definition, the WisDOT Facilities Development Manual
  06-15-30, and Fontanka 2021 (St Petersburg courtyard snow piled over 2.5 m against walls; text only): grit turns to
  brine and traffic grinds it fine (the grey-brown colour, not sand-yellow); a windrow is the ridge the blade leaves
  along its edge (the cut faces the road).
- Gap: few photos of Russian courtyard banks after weeks of freeze-thaw were usable (e1.ru answered 403), so the
  heights and the crust come from the Canadian and Moscow street photos above.

**What changed:**
- **`street_build.cpp`: one `Mound` heightfield for banks and corner piles.**
  - Section: a rounded shoulder, plus a straight plough-cut face meeting it at a lip (smooth min, 3-8 cm round).
  - A cut line that wanders 0-12 cm inward only. The section is squeezed toward the back, so the back foot stays on
    the footprint.
  - Variation along the bank: individual loads every 0.7-1.6 m, slumps, lip breaks with a debris fan of the bank's own
    snow, shovel-cut ends where a walkway gap is, plough tails elsewhere, and a sun-worn side.
  - Mesh: across lines follow the lip (`TOf`, so the lip is always a grid line, the only hard crease). Spacing comes
    from the curvature, so the mesh stays within 9 mm of the function across the bank and 14 mm along it. Normals
    come from the function, so the soft snow is smooth-shaded.
  - Only vertices a triangle uses are emitted. The mounds are computed on worker threads and emitted in plan order,
    so the output is deterministic. Result: 30 mounds, 127k triangles, 0.21 s.
- `street_plan.cpp` / `street.h`:
  - `Pile.shovel0/1` mark the ends that a walkway gap cut.
  - `SnowSkirt` is a linear distance ramp: 1 at the footprint, 0 at `kSnowSkirtReach` (0.45 m), up to 3 under the
    store.
  - `NeedsSnowGround` marks the ground cells the ramp reaches.
- `scenery.cpp`:
  - The ground writes the ramp to `extra.y` (grid and fine vertices).
  - Coarse cells the ramp reaches are split to 1 m (`refined = 2`).
  - A slush cell in a puddle bowl's column or row stays coarse, so it does not take the 5 cm split. The ramp is linear
    beside a bank, so the coarse cell still carries it.
  - Ground: 148.7k triangles (main 140.2k).
- `street_mat.hlsli`: the kind 0 body is gone. `streettest` §12 checks:
  - visible bank vertices stand on their store's footprint (+3 cm);
  - 5-50 % of the snow area is steeper than 60 degrees (26 %);
  - every bank over 3 m has a crest that varies by at least 3 % (least 5.2 %);
  - no slush ramp lies past the reach;
  - two mutations: a vertex 30 cm out, and a uniform crest.

  The footprint check found the old wander pushing the back foot 12 cm out, and corner-pile lobes 11 cm out. Both are
  fixed.

**Checked:** streettest 107/107, layoutcheck pass (the walk to entrance_2 is clear), and BuildScene +0.36 s vs main
(median of 8 interleaved runs).

## 13. The hero porch on the shared precast steps (2026-12-19, claude-1, branch `shading/roofs-floors`)

`Porch()` in `street_build.cpp` no longer builds the landing and steps from axis boxes with a darker sunk block for a
chipped nosing. It calls `BuildPorchSteps` (`src/geometry/block_roof.cpp`), the generator the block porches use, with
the plan's numbers: risers, riser, tread, landing depth and width. The blocks reach 5 cm below local ground, as the
boxes did. It has no cheek walls, because the pram rails and the canopy posts stand beside this flight. The nosings,
dished treads, painted angles and snow keep now come from the same footfall field as every other entrance, and the
canopy, posts, rails and lights are unchanged.

Verification:
- streettest: 107 checks, 0 failed.
- layoutcheck: passes.
- run_tests: 26/26.

layoutcheck first failed `walk_street_to_entrance_2` at the landing. Its ground ray skipped the steep face of the
chipped arris and fell through the block. The fix is in layoutcheck (a [coordinator] hook commit), not in the porch.

## Ingenuity

- **Reuse:** the parked cars (§11) build one height field of each car's top surfaces (`CarBuild::hfTop`, in `car_model.cpp`). That one field drives the settled snow (slope, rounded edges, a windscreen-base drift from its Laplacian), the draped tarpaulin, and the car's snow-catching footprint for a later snow system. The same `CarBuild` record carries wheel contacts, panel gaps and measured dimensions to `cartest`, and is ready for physics. The road spray is one function of wheel position (`RoadSpray` in `car_model.cpp`). It drives the scanned crust on the body and the slush colour of the tyres, and the same field could tell a snow or melt system where the car sheds slush when it drives off. The `asphalt_snow` scan serves the road's packed snow and the cars' grit film alike. The route is data, not just meshes. `StreetPlan` (`street_plan.cpp`) answers the ground height at any point analytically, and the plan emits `layoutPaths` for the car, the refuse truck and the walk to `entrance_2`, with steps and slopes, plus `layoutBoxes` for the bays, bin pad, turning area and 30 `snow_store` piles. `layoutcheck` already reads them. The same paths are ready-made routes for courtyard-life cars (scenery track), a snowplough or traffic system, and the `snow_store` boxes say where a snow-accumulation system should pile cleared snow (physics/weather, HANDOFF "Snow that actually builds up"). The ground skirts (`Ground::Skirts` in `scenery.cpp`) are built from the grid's own vertex cache, so the list of class-border edges with their two heights is a ready map of every ground ledge: physics can use it as collision ledges, layoutcheck as trip edges, and a snow or water system as the line where drift and run-off stop. The `PuddlePlane` records (§9) are the street's water discs: the same record drives the water mesh, the PPR mirror plane and its finite-disc test. Later it can also give tyre-splash and ripple spots, the boundary where snow melts into the water, and a footstep "wet" query, without searching the mesh. The puddle bowls (§10) are one analytic function (`StreetPlan::DriveY`) that sets the water level (spill height), the hidden water rim, the fine ground mesh and the streettest shoreline check, and the kind 2 shader reuses the road's own asphalt scan and wet model, so one change fixed the geometry, the PPR bound and the look together.
- **Shortcut:** for the cars (§11), the rim's vents are real holes, but its spokes are one dished disc. The glass is clear (`car_clear_glass = 1`, `VF_VEHICLE`, since §11.7 and #58); with the switch off the windows show no cabin and the lenses are flat. But the snow is a height field over the car's top, so it cannot overhang an edge (the lip attempt made jagged flaps), and the headlamp lens has no flute pattern, so unlit lamps read as dark rings. Also avoided using the body or lane width as the vehicle path. The bands include off-tracking at the actual turn radius: 1.611 m + 0.63 m + 2 × 0.2 m = 2.7 m for the VAZ-2101 and 3.8 m for the GAZ-53 truck, which is what QA's failure exposed. Taken on purpose: the GAZ-53A and VAZ-2101 turning radii are derived, not sourced (S6, S7). The truck path breaks if the real outer radius is above about 8 m, because the band would then clip the north fillet. The 1.5 % drive cross-fall is below the norm, deliberately, as on real old courtyard drives. Avoided for the verge edge: hiding the 7 cm step only with curb stones, which failed wherever a stone tipped or cracked; the skirt closes it in the ground itself. Where it breaks: the skirt is one material per edge (soil, S15), so a concrete-haunched kerb (S16) would need a material swap, and it is flat, with no crumbled soil lip. Puddle planes (§9): the hero disc is picked as "the listed puddle nearest the door". Where it breaks: if a config puts another puddle nearer the door, that one takes the `entrance_2_approach` id and the hero moves with it. `streettest` only checks that the id stays on the nearest disc. Each plane is also one flat disc at a single level; a real puddle's outline follows the settled asphalt, so the mirror reaches exactly to the drawn circle and not to a ragged shoreline. Puddle bowls (§10): the bowl's floor is levelled toward the centre's design height, a modelling choice, not measured settlement. Where it breaks: a puddle on a steep slope (fall x radius above the bowl depth) gets a small, spill-limited level, and the fine 5 cm ground costs 85.6k triangles for five puddles; ten times more puddles would want a graded mesh. Under the water the asphalt is the road's scan at x0.35: up close it reads as dark wet asphalt, and real puddles with silt or leaves on the bottom would look different. Snow mounds (§12): avoided noise on a fixed grid and placed primitives (clods, chips, lines); every bump is the mound function's own. Where it breaks: a heightfield cannot overhang, so a plough lip that curls over its face (S-W5) cannot be built, and the 281 m street bank costs as many triangles per metre as the hero's.
- **How did they:** for the cars (§11), `cartest` measures the built mesh against the cited figures. Every body dimension is within 0.00 %. All 10 joints per car are 4.0 mm grooves at least 12 mm deep, found by rays. Every tyre sits within 1.3 mm of the ground, at least 35 mm from the body, at up to 29,902 triangles a car. The new `spray` check decodes every paint vertex and requires spray of at least 0.4 below 0.3 m and under 0.05 above 1.0 m on every driven car. The drainage is real geometry. The gutter sags 6 cm between inlets about 26 m apart (about 5 ‰), and the 19 storm inlets sit exactly at the profile's low points, which `streettest` checks (95/95 since the puddle checks in §9). The accessible crossing measures 3.7 % along and 2.3 % across on the built mesh, not on paper. The ground has no hole anywhere along 278 m of height steps: `scenerytest` samples them every 2 mm and finds 0 of 139,115 samples open (12 exposed runs with the stones alone), for 622 triangles. The puddle records are checked against the built mesh, not against the plan: exact float level, rim within 0.1 mm, centroid within 1 mm, and a mutation of either field fails the test. The puddle shorelines (§10) are checked on the built mesh along 720 rays: within 2 mm of the bowl's contour (the 1 m grid was 0.3 m off), with 0 T-junctions in the ground.

## Restart point

Snow stores (§12) are on `street/snow-mound`; their shading is on `shading/snow` (`shaders/snow.hlsli`, `docs/agent-reports/shading.md`). Parked cars (§11) landed in #61 (`street/car-models`). Verify with
`cmd //c "tools\\build.cmd build-cars"`, `python -I tools/run_tests.py build-cars` and `./build-cars/cartest.exe --verbose`.
Captures are in `review/cars/` (r1-r5), sheets are in `review/street/sidebyside/cars2_*_ref.png`, and timing is in
`review/perf/ab/cars*_*.json` in the shared tree. The clear-glass variant is `review/perf/variants/cars2g`: its own
`data/scene.cfg` with absolute asset paths. Next: set `car_clear_glass = 1` when the vehicle-glass flag lands. After
that, a contour-following snow mesh for the overhang (§11.7) and the headlamp lens pattern. Older work below is done; nothing is
half-edited. If more work is needed:
- Puddles up close (§10) are committed locally on `street/puddle-closeup` (`../stalwart-puddle-closeup`), not pushed. Captures and timing are in `review/puddle-closeup/` in the shared tree. Verify with `cmd //c "tools\\build.cmd build-puddle"` and `python -I tools/run_tests.py build-puddle`.
- Puddle planes (§9) are committed locally on `street/puddle-planes` (`../stalwart-puddle-planes`), not pushed. The coordinator still has to run the byte-identical lookdiff.
- Verge skirts (§8.1) are committed on `street/verge-skirt` (on top of PR #27's two commits), not pushed. To verify:
  `cmd //c "tools\\build.cmd build-verge"`, then `./build-verge/scenerytest.exe --strict-seams` must show 0 exposed
  runs and fail only on `seam_height`. Captures are in `review/street/verge_look/` in the shared tree.
- After the coordinator adds `porch_` to `[containment] exempt`, run `./build-street/layoutcheck.exe`. It should pass with no street rows failing.
- Done (2026-12-18): the recess was opened in c0543fc and the tower-jamb slits closed in #32. `[street] route_door_out = -0.03`: the walk now ends 0.5 cm in front of the door handle. -0.05 runs into the handle (10 rust_metal triangles at (7.41, 1.07, 0.05)) and fails layoutcheck's `walk_street_to_entrance_2`.
- Rebuild with `cmd //c "tools\\build.cmd build-street"` and verify with `python -I tools/run_tests.py build-street`.

## Bin pad and tyre swans

Round 1 rebuilds the existing bin pad models in `scenery_life.cpp`. The bins use stamped side profiles, dents, a welded rim, rear hinge barrels and folded lids on the same pivot. The original pad and bin arrangement set the scale. The gathered bag mesh serves both loose bags and visible loads inside open bins. One strip mesher provides smooth normals and metre coordinates for stamped panels, bags, tread rings, turned sidewalls and the cut swan neck. The bins and planters retain their stock materials. The swan uses the existing scanned white enamel finish along the whole tread strip. The swan strip tapers from 16 to 12 mm. Lighting and shaders retain the stock paths.

### References

- The 750 L Russian side-loader photos and dimensions show a tapered shell with welded corners, angle reinforcement and a separate lid. The modern supplier is a construction analogue for the existing courtyard bins. [Osservis steel container](https://osservis.ru/konteyner-dlya-musora-0-75-m3-metall-2-mm-s-kryshkoy/), [Tara-51 construction details](https://www.tara-51.ru/konteynery-dlya-musora/musornye-konteynery-i-baki/konteyner-dlya-musora-metallicheskiy-075-kuba-c-kryshkoy)
- The filled bags have a rounded load, slack toward the supporting ground, and a cinched neck with gathered material above the tie. [Kerala State Suchitwa Mission bag photographs](https://haritham.kerala.gov.in/upload/publications/1723879520-ban-on-single-use-plastic-products-in-kerala.pdf#page=14)
- The collection tyre swan has a curved strip cut from the tread, a turned sidewall and a worn white finish. The Anapa yard photographs show the same reading in context. The plain planter keeps a circular bead and leaves its tread exposed. [Powerhouse collection object 91/1207](https://collection.powerhouse.com.au/object/112070), [Modelist-Konstruktor Anapa yard photographs](https://modelist-konstruktor.org/country-house/swan-lake), [Tyre planter photographs](https://felderrushing.blog/2023/11/23/tire-planter-rolling-with-recycling/)

### Ingenuity

- The same sampled strip connects the bin's smooth metal ribs to the tyre, neck and bag meshes. The tyre and tread share the same strip sampler with different profiles. Stock material routing handles the finish.
- The geometry carries the pressed edges, lid thickness, hinge positions and rolled tyre bead, so those features survive a change of viewpoint and outdoor lighting.
- The fixture checks object-level geometry and material assignment, and the ordinary scene test checks triangle winding and vertex frames. Paired near and walk views check what remains legible at the normal approach.

### Round 1 measurement and geometry handoff

Round 1 stock versus candidate at 1600 × 900, 4× MSAA: 1,589,468 versus 1,615,076 triangles (+25,608 under the revised +26,000 budget), 4.618 versus 4.641 ms street_overview (+0.023 ms, noise 0.278 ms), and median BuildScene 9.677 versus 9.763 s (+0.086 s). Raw timings and the stock and round 1 captures are in review/street/bins-swans-r1. Round 1 showed a readable tyre strip and good bag silhouettes, with dark bin fronts and unnaturally rectangular paint chips. The coordinator kept the geometry and handed the finish to another session. The final geometry uses three 20 mm front ribs and a uniform swan material, and replaces overlapping lid boxes with a single folded shell. These timings describe the rendered first round; the geometry handoff did not start a new look round.

The exact stock fixture passed geomtest at 1.706 m² coplanar area against the unchanged 1.75 m² limit. Round 1 added 0.132 m² of same-material bin overlap. The folded shell joins the lid faces at boundaries and removes the coplanar overlap from the earlier plate and folded-edge boxes. All 39 courtyard fixture positions and yaws match stock exactly. The final geometry passes the registered test suite and street ownership check. The paired GPU and BuildScene measurements above are from round 1. Nine optional albedo texture checks were skipped in the final test worktree because scan files were absent there.

## Paint on the bins and tyre swans, claude-1, 2026-12-22, branch `street/bins-paint` (on codex's shapes, 6e0f9ea)

### References
- GOST 12917-78 https://meganorm.ru/mega_doc/norm/gost_gosudarstvennyj-standart/27/gost_12917-78_gosudarstvennyy_standart_soyuza_ssr.html
  (in force 1980 to 1985): household-waste containers of 2 mm sheet, 1.5 mm lids, hot-dip galvanised, painting allowed instead. So a fresh
  flake shows dull zinc, and rust sits where the wear is deep. It names no colour.
- https://skillbox.ru/media/design/shinolebedi/: tyre swans are cut from tyres and painted white. Shapes and the worn white finish: the
  section above. No photo was held to put beside the render.
- **Estimated:** all colours, how much paint is gone, and that it goes from the tread's blocks before its grooves.

### What changed
- One finish, yard enamel (`ShadeYardEnamel`, street_mat.hlsli): MAT_PAINTED_METAL with panelSize.y <= -3. Chalked paint with rain runs,
  flakes where the piece stands proud (a wear value per vertex: ribs, the dent, tread blocks, cut edges), at a sheet's rim and at its foot, and
  under them zinc and rust, or grey rubber. Dirt at the ground line. The constant is mirrored in scenery_life.cpp and street_mat.hlsli.
- Bins: one lot of grey-blue or grey-green per yard, faded unevenly, one ochre bin. Snow lies on a closed lid, knocked off round the handle.
- Swans: white with an orange beak. Flakes are laid out by true lengths along and round the strip, so they do not stretch.
- weathering.hlsli: rain leaves almost no film on this chalked paint, which removes the hard lamp glare on the lid.
- scenerytest: paint pale and rough, wear and sheet place in range, rubber only on swans, the tread worn before the grooves, two paints in
  the yard. streettest skips snow with panelSize > 0, as on `shading/sill-snow`.

### Budgets (none was set | measured), against 6e0f9ea
- GPU 1600x900 (steadyab, 5 rounds): street_bins +0.091 ms (0.930 -> 1.021, noise 0.077: a real cost, in that view only); street_overview
  -0.001 (noise 0.284), street_entry -0.008 (0.099).
- Triangles: +576, the snow on the one closed lid. run_tests 28/28, 0 warnings. The new scenerytest checks have no mutation checks.

### Look (2 of 2 rounds, `review/street/bins-paint-r1` and `r2`, before: `review/street/bins-swans-r2`)
Giveaways left: the sides turned away from the light stay dark (`bin_close`); up close the flakes' outlines are rounded noise shapes; the
snow on the lid has a hard end where it meets the handle's gap; the enclosure's concrete is still near black.

### Ingenuity
- **Reuse:** one finish serves steel bins and rubber swans; its rust is the parked cars' scan, and its wear follows the shapes codex built.
- **Shortcut:** flakes are noise in the shader, not lifted paint. Seen from under half a metre their edges are flat and rounded.
- **How did they:** the housing office brushed on whatever paint it had and never stripped it, so it fails where things are knocked and wet;
  the code puts wear in exactly those places.

### Restart point (paint)
Waits for the look verdict; no further round.

## Litter urn at the hero porch (2026-12-22, claude-2, branch `street/litter-urn`)

- **Fault** (claude-1's walk, finding 10): a 16-sided tub with flat faces, a paper-thin lip and an empty, clean inside.
- **Now** (`Turned`, `Urn` in `street_build.cpp`): a casting turned from a profile, 56 sides with smooth normals: stepped foot,
  tapered body, a 5.5 cm thick rounded lip. Chips are pushed into the lip and foot and the normals are taken from the moved
  surface, so each break catches the light. Inside: a bag, pressed rubbish, a bottle and a carton. Same footprint as before.
- **Reference:** current Russian catalogues of concrete urns (productcenter.ru 302 to 305): 0.4 x 0.4 x 0.6 m. No Soviet
  drawing or photo was found; the profile is an estimate.
- **Ingenuity:** `Turned` takes any profile and any deformation, so bollards, flower vases and well rings can use it.
- **Known misses:** snow lies on the lip only as the shader puts it there, without thickness; no test of its shape.

## Lawn teeth on the road at the curved curbs (2026-12-22, claude-2, branch `street/curb-spikes`)

- **Fault** (seen from `street_entry`): white triangles of snow on the asphalt along both mouth curbs. The ground grid gave each
  0.5 m cell wholly to lawn or road, so the lawn's corners stuck out past the arc.
- **Now** (`Ground::CutCell`, `scenery.cpp`): a cell the arc crosses is cut along it, 7 cm behind the curb's face, so the cut and
  its short chords lie under the stone. The snow map is painted from the same triangles, so its smudges on the road went too.
- **Check:** `streettest` [7]: no soil triangle reaches past a fillet's arc. `scenerytest` seams: 0 T-junctions.
- **Ingenuity:** exact curve with no finer grid: a few cut cells instead of a smaller cell size along the whole street.
