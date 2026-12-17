# Realism reference: Soviet panel flat, courtyard and street (quality-review track)

Compiled 2026-12-16 by the independent quality and realism review track. It records what "realistic" means for
Stalwart's nine-storey precast block (a II-49-class Brezhnevka, built 1965–1985 and still occupied in the 2000s: the facade carries PVC windows, satellite
dishes and AC units, and the interior track models a flat furnished in the 1980s and lived in since), its
kitchen, and the route from the public street to `entrance_2`. Every machine-checked number is in
`data/realism_limits.cfg` under the row id given here (R-xx). The validators read that file; nothing is hard-coded.

How to read the table:

- **Range** is the band a validator accepts. Where a norm gives only a minimum, the upper bound is a stated heuristic.
- **Uncertainty** says how far the figure can be trusted: *norm* means a quoted clause of a Soviet or Russian
  standard; *catalogue* means published plans of a real series; *derived* means computed from verified inputs;
  *heuristic* means a modelling judgement with no norm behind it.
- Norms are paraphrased, not quoted. Several are historical (SNiP 2.08.01-89 lost force in 2003, SNiP 2.07.01-89 was
  replaced by SP 42.13330), which suits a block built and furnished in the 1970s–80s. A 1965–1985 block was designed to the older SNiP
  II-L.1-71, whose limits are similar but which I could not read in full (see "Gaps").

## 1. Building and apartment

| Id | Quantity | Range used | Source (what it says) | Uncertainty |
|---|---|---|---|---|
| R-01 | Floor-to-ceiling height | 2.45–2.75 m | [SNiP 2.08.01-89\* §1.1](https://meganorm.ru/Data1/1/1909/index.htm): at least 2.5 m (2.7 m in the coldest subregions). [SNiP II-L.1-71 amendment](https://meganorm.ru/Data2/0/4294820/4294820797.htm) (via search summary): the same 2.5 / 2.7 m. [T—Zh on II-49](https://t-j.ru/ii-49-plan/): 2.50–2.58 up to 2.64 m. [T—Zh on P-44](https://t-j.ru/p44-plan/): about 2.64 m. | norm + catalogue; −5 cm allows for later floor finishes |
| R-02 | Floor-to-floor height | 2.6–3.0 m (scene 2.8 m) | SNiP 2.08.01-89\* §1.1: social housing recommended at no more than 2.8 m (3.0 m in cold subregions). II-49: 2.64 m ceiling + 0.14 m slab ≈ 2.8 m ([T—Zh](https://t-j.ru/ii-49-plan/)). | norm + derived |
| R-03 | Kitchen area | 5.5–10.5 m² | II-49: about 6–7 m² in typical flats, catalogue plans 5.9–6.7 m², two-room flats up to 9.4 m² ([T—Zh II-49](https://t-j.ru/ii-49-plan/)). P-44 (1979+): 8–10 m² ([T—Zh P-44](https://t-j.ru/p44-plan/)). SNiP 2.08.01-89 §2.4 later required ≥ 8 m² (5 m² allowed in some city types). | catalogue (series era); the 8 m² rule postdates the block |
| R-04 | Minimum widths | kitchen 1.7 m, entry hall 1.4 m, corridor 0.85 m, WC 0.8 × 1.2 m | SNiP 2.08.01-89\* §2.7 (disabled households: kitchen 2.2, hall 1.6, corridor 1.15 m). Internal corridors at least 2.1 m high (§1.1). | norm (1989); older II-49 halls are often narrower, so the hall rule is a warning |
| R-05 | Living room and bedroom areas | living 14–22 m², bedroom 8–16 m² | SNiP 2.08.01-89\* §2.4: living room ≥ 14 m² (one-room flat) or ≥ 16 m² (2+ rooms), other rooms ≥ 8 m². II-49 plans: 18–19 m² main room, 9.1 m² small room ([T—Zh](https://t-j.ru/ii-49-plan/)). | norm + catalogue |
| R-06 | Bathroom / WC | bath 1.8–4.0 m² | II-49 sanitary cabin: bath about 2 m², WC about 0.8 m²; one-room flats have a combined bathroom ([T—Zh II-49](https://t-j.ru/ii-49-plan/)). | catalogue |
| R-07 | Wall and slab thicknesses (review only) | facade 0.28–0.34 m; bearing walls 0.14 m (P-44 0.14/0.18); partitions ~0.08 m; slabs ~0.14 m | II-49 facade panels 28–34 cm, single-layer expanded-clay concrete or three-layer; interior bearing panels ~14 cm; gypsum-concrete partitions around corridors and the sanitary cabin ([T—Zh II-49](https://t-j.ru/ii-49-plan/)). P-44: facade ~30 cm, partitions ~8 cm ([T—Zh P-44](https://t-j.ru/p44-plan/)). | catalogue |
| R-08 | Common stair | flight ≥ 1.05 m wide, slope ≤ 1:1.75, 3–18 risers per flight | SNiP 2.08.01-89\* §1.17 and table 3 (sectional blocks of 3+ storeys). | norm |
| R-30 | Window area / floor area (review only) | 1:5.5 to 1:8 | SNiP 2.08.01-89\* §1.3\*. A 1.5 × 1.45 m window (2.2 m²) suits a 12–17 m² room, so a 6–7 m² kitchen with the same window is generously lit. | norm |

## 2. Kitchen furniture, appliances and clearances

| Id | Quantity | Range used | Source (what it says) | Uncertainty |
|---|---|---|---|---|
| R-10 | Worktop height and depth | top 0.83–0.92 m, depth 0.45–0.65 m | [GOST 13025.1-85 table 6](https://www.kontur-extern.ru/info/normativ/document/9/235402-mebel-bytovaya-funktsionalnye-razmery-otdeleniy-dlya-khraneniya-gost-13025-1-85): worktop 850 or 900 mm, cabinet-table depth 600 mm (inner space at least 460 mm). | norm |
| R-11 | Wall cupboard | depth 0.25–0.37 m; bottom 1.28–1.60 m; top ≤ 2.35 m | Same table: wall cupboard 300 mm (±35 mm), at least 450 mm above the worktop, highest everyday shelf at most 1900 mm (higher shelves allowed for rarely used items). Bottom height = 850 + 450 mm is my derivation. | norm + derived; the 2.35 m cap is a heuristic |
| R-12 | Gas stove | top 0.82–0.90 m, width 0.48–0.62 m, depth 0.43–0.62 m | [GOST 10798-85 table 2](https://meganorm.ru/Data1/4/4819/index.htm): floor stoves 850 mm high; widths 500 mm (520/550/600 free-standing); depths 450 and 600 mm. Column mapping in the online copy is garbled. | norm, mapping uncertain |
| R-13 | Refrigerator | width 0.48–0.64 m, depth 0.50–0.68 m, height 0.80–1.70 m | No primary source found. ZIL-63 (1976–1988) was the best-selling ZIL model ([Mail.ru history](https://vfokuse.mail.ru/news/64654111-chto-bylo-zil-kak-sovetskiy-holodilnik-svyazan-s-kosmosom/)). Minsk-16 KSh-280 was a 280 l model ([Atlant parts catalogue](https://files.atlant.by/kds/006/docs/4q0p4up9.doc)); modern 280 l units are about 0.6 × 0.6 × 1.5 m. Small Saratov units were under 1 m tall. | heuristic (wide band on purpose) |
| R-15 | Cast-iron radiator | height 0.35–0.65 m, depth 0.06–0.17 m | [GOST 8690-94](https://meganorm.ru/Data2/1/4294853/4294853445.htm): 500 mm centres, section height at most 600 mm, depths of 100 or 160 mm by row. An MS-140 passport says the "140" in the name is the 140 mm section depth (search summary). | norm |
| R-16 | Radiator placement | ≥ 60 mm above the floor, ≥ 50 mm below the sill board, ≥ 25 mm from the plaster | [SNiP 3.05.01-85 §3.20](https://zakonbase.ru/content/part/373079) (via search summary). Radiators sit under the window. | norm |
| R-17 | Dining table height | top 0.68–0.78 m | Heuristic. [GOST 13025.3-85](https://www.kontur-extern.ru/info/normativ/document/9/301440-mezhgosudarstvennyy-standart-mebel-bytovaya-funktsionalnye-razmery-stolov-gost-13025-3-85) covers tables but I did not read its table. | heuristic (warning only) |
| R-18 | Interior door | opening 2.1 m high and 0.7/0.8/0.9 m wide; leaf ~2.0 m high, 0.55–0.92 m wide | [GOST 6629-88](https://meganorm.ru/Data2/1/4294853/4294853218.htm): door designations give the opening in decimetres (e.g. 21 × 10 dm); some leaves are 2071 mm high. The leaf tables are drawings, not text, so leaf widths are derived (~70 mm narrower than the opening). | norm (designation) + derived |
| R-19 | Window and sill | sill board 0.75–0.95 m above the floor | [GOST 11214-86](https://gostinfo.ru/catalog/gost/4118891) window marks give the opening in decimetres (OR 15-15 = 1.5 × 1.5 m). This block uses a 1.5 × 1.45 m opening with a 0.85 m sill (`block_gen.cpp`). No sill-height clause found. | derived / heuristic |
| R-20 | Walking space | ≥ 0.60 m absolute, ≥ 0.85 m comfortable; 1.9 m headroom | SNiP corridor 0.85 m (R-04). NKBA walkway 36 in (0.91 m), work aisle 42 in (1.07 m) for one cook ([NKBA guideline summary](https://inspectapedia.com/BestPractices/Kitchen_Design_Principles.php); [NKBA PDF](https://kb.nkba.org/uploads/2022/05/Kitchen-Planning-Guidelines.pdf), blocked to automated fetch). Soviet kitchens of 6 m² rarely reach the NKBA aisle, so 0.85 m warns and 0.60 m fails. | norm + foreign guideline + heuristic |
| R-21 | Chair pull-out | clearance box ≥ 0.60 m deep behind the table edge | NKBA: 36 in (0.91 m) from a table edge to a wall with no traffic behind the diner; 65 in if it is also a walkway (same summary). 0.60 m keeps a pulled-out chair plus a sitting person. | foreign guideline + heuristic |
| R-22 | Appliance door swing | clearance ≥ 0.45 m deep in front of a fridge or oven | NKBA: 21 in (0.53 m) standing space beside an open dishwasher door; 15 in landing beside a fridge. A 0.5–0.6 m wide fridge door sweeps a quarter circle of that radius. | foreign guideline + derived (warning only) |
| R-23 | Clearance above the hob (review only) | ≥ 0.61 m to a hood, ≥ 0.76 m to an unprotected cupboard | NKBA 24 / 30 in (same summary). | foreign guideline |
| R-34 | Thresholds | ≤ 0.025 m | [SNiP 35-01-2001 §3.23](https://meganorm.ru/Data2/1/4294848/4294848069.htm). | norm (accessibility) |

## 3. Courtyard, street and vehicles

| Id | Quantity | Range used | Source (what it says) | Uncertainty |
|---|---|---|---|---|
| R-40 | Distances from windows | play area ≥ 12 m, adults' rest ≥ 10 m, sport 10–40 m, household pads ≥ 20 m, dog walking ≥ 40 m | [SNiP 2.07.01-89\* table 2](https://meganorm.ru/Data1/1/1900/index.htm) (also [Garant](https://base.garant.ru/2305985/)). | norm |
| R-41 | Parking bay | must hold a 4.07 × 1.61 m car (≥ 4.3 × 2.1 m); 5.0–6.2 × 2.3–3.6 m recommended | VAZ-2101: 4073 mm long, 1611 mm wide, 2424 mm wheelbase ([Wikipedia](https://en.wikipedia.org/wiki/VAZ-2101), [vazbook](https://www.vazbook.ru/en/01/21011/main/tech/tehnicheskaya-harakteristika-avtomobiley)). Modern minimum bay 5.3 × 2.5 m ([normacs on SP 113.13330](https://www.normacs.info/answers/5717)). Courtyards of the period had no marked bays; cars stood on drive edges and verges. | catalogue + modern norm |
| R-42 | Play area size | ≥ 100 m² (warning) | Table 2: 0.7 m² per resident, which may be halved for 9+ storey blocks. Four sections × 36 flats × ~3 people ≈ 430 residents, so 150–300 m². | norm + derived |
| R-43 | Refuse point | ≥ 20 m from windows, play and rest areas; ≤ 100 m from entrances | SanPiN 42-128-4690-88 §2.2.3, via a court decision ([search summary](https://base.garant.ru/2156876/)); SNiP 2.07.01-89 table 2 note (20 m from play, sport and rest areas). | norm |
| R-44 | Refuse containers and trucks | 0.5–0.75 m³ steel containers, 3–8 per pad | Soviet refuse trucks served 500, 600 and 750 l containers: M-30 (GAZ-53, from 1966) carried eight 0.75 m³ containers; 53M (GAZ-53, 1965) and KO-413 (GAZ-53-14, 1987) used compacting bodies ([Kolesa.ru history](https://www.kolesa.ru/article/te-chto-grokhochut-po-utram-istoriya-sovetskikh-musorovozov)). | catalogue; pad area is a heuristic |
| R-45 | Parking to windows | ≥ 10 m (≤ 10 cars), 15 m (11–50), 25 m (51–100) | SNiP 2.07.01-89\* table 10 (§6.39\*), measured from windows to the lot edge or garage wall; window-less end walls 10 m. Garages within 800 m walk (§6.33). | norm |
| R-50 | Sidewalk width | ≥ 0.75 m (secondary drive), 1.0 m (main drive), 1.5 m (residential street) | SNiP 2.07.01-89\* table 8\*. | norm |
| R-51 | Accessible route width | ≥ 1.2 m one way (ramp ≥ 1.0 m), 1.8 m for two wheelchairs | [SNiP 35-01-2001 §3.3, §3.29](https://meganorm.ru/Data2/1/4294848/4294848069.htm). Postdates the scene; the "accessible" path kind models a pram route. | norm (later era) |
| R-52 | Longitudinal slope | walk ≤ 8 %; accessible ≤ 5 % (≤ 10 % for ≤ 10 m); drives ≤ 7–8 % | SNiP 2.07.01-89\* table 8\* (main drives 70 ‰, secondary 80 ‰) and §6.24 (≤ 50 ‰ on routes for disabled people, no ramps over 100 ‰); SNiP 35-01-2001 §3.3. The 8 % walking limit is a heuristic that follows the drive limit. | norm + heuristic |
| R-53 | Cross slope and drainage | sidewalks 1–2 %; carriageway 2–2.5 %; gutters ≥ 0.5 % longitudinal | SNiP 35-01-2001 §3.3 (1–2 %). A partly parsed table of the 1989 norms gives 20–25 ‰ crossfall for asphalt and a 5 ‰ (4 ‰) minimum gutter fall ([dnaop excerpt](https://dnaop.com/html/56121_9.html), via search summary). The validators add about 1 % for mesh noise. | norm, crossfall table partly verified |
| R-54 | Curbs | ≤ 0.04 m where a route crosses a drive; ≥ 0.05 m along paths; exposed street curb ~0.15 m | SNiP 35-01-2001 §3.4. The 0.15 m exposed curb is common practice, not a clause I read; the scene uses 0.14 m. | norm + heuristic |
| R-55 | Steps | riser ≤ 0.15 m (warn), ≤ 0.17 m (fail); tread ≥ 0.30 m; outdoor stairs recommend riser ≤ 0.12 m and tread ≥ 0.40 m | SNiP 35-01-2001 §3.28 (tread ≥ 0.3 m, riser ≤ 0.15 m, slope ≤ 1:2) and §3.9 (outdoor recommendations); SNiP 2.08.01-89 slope 1:1.75 for common stairs. The block's porch has 3 risers of 0.15 m (`docs/agent-reports/geometry.md`). | norm |
| R-56 | Drives | lane 2.75 m on two-lane main drives; 3.5 m single-lane drives; 5.5 m along facades with entrances (two lanes for 5+ storeys); 4.2 m combined drive and walk for detached blocks up to 9 storeys; passing bays 6 × 15 m at most every 75 m; dead ends ≤ 150 m with a turning area; curb radii 5 m on local streets | SNiP 2.07.01-89\* table 8\*, §2.9 and note, §6.22. HANDOFF's 12 × 12 m dead-end turning area is confirmed by a secondary source ([zakonbase](https://zakonbase.ru/content/part/113782?print=1)); §6.20 asks for a 16 m island for car turning loops. The courtyard of the scene is a continuous 160 × 230 m asphalt field; the norm lays asphalt as drives and pads. | norm |
| R-57 | Car (VAZ-2101) | width 1.611 m, wheelbase 2.424 m, tracks 1.349 / 1.305 m, turning radius 5.6 m at the outer front wheel, height 1.38–1.44 m | VAZ-2101 manual and spec tables ([vazbook](https://www.vazbook.ru/en/01/21011/main/tech/tehnicheskaya-harakteristika-avtomobiley), [autodata](https://www.autodata1.com/en/car/compare/vaz-2101-12-62-hp)). The centreline radius 4.9 m = 5.6 m − half track (derived). | catalogue + derived |
| R-58 | Refuse truck (GAZ-53 class) | width 2.38 m, length 6.395 m, wheelbase 3.70 m, tracks 1.69 / 1.72 m; turning radius ~8 m (unverified) | [GAZ-53 (Wikipedia)](https://en.wikipedia.org/wiki/GAZ-53), [legion.wplus.net](https://legion.wplus.net/guide/army/tr/gaz53.shtml). No source in reach gave the turning radius; 8 m at the outer wheel is a common figure for this wheelbase and is marked unverified. Body height above the 2.2 m cab is uncertain, so the 3.0 m headroom check is provisional. | catalogue + unverified |
| R-59 | Fire access | a 6 m access strip at least 5 m from the facade when the drive is > 25 m away | SNiP 2.07.01-89\* §6.19. The fire-access headroom and turning radius in the limits file are heuristics. | norm + heuristic |
| R-60 | Lighting levels | main drives 4 lx, secondary drives and walk-in drives 2 lx, household and refuse pads 2 lx, playgrounds 10 lx; main entrance pad 6 lx and 4 lx on the 4 m path to it | [SNiP 23-05-95 table 12 (§7.31) and §7.55](https://meganorm.ru/Data1/1/1898/index.htm). | norm (renderer cannot measure lux; used for review judgements) |
| R-61 | Distance to the nearest lamp along walking routes | ≤ 20 m (warning) | Heuristic: 2–4 lx from one 100–250 W lamp on a 6–8 m pole reaches roughly 15–20 m. | heuristic |
| R-62 | Lamp mounting height | 3.5–13 m | SNiP 23-05-95 §7.18–7.19 (≥ 3.5 m for shielded fittings, ≥ 3–4 m for diffusers) and table 9 (6.5–13 m for street fittings by flux). | norm |

## 4. Decisions these references change (for the build tracks)

- **Kitchen size.** A II-49 kitchen is 5.9–7 m² behind one 1.5 m window. With a 600 mm counter run, a 500–600 mm
  stove and a 600 mm fridge, the walking strip is often below the NKBA 1.07 m aisle. The validators accept 0.60 m and
  warn below 0.85 m. The interior track should give actual widths, not a generous modern plan.
- **Ceiling.** At 2.8 m floor-to-floor the finished ceiling sits at 2.50–2.64 m. A pendant over the table hangs
  about 0.5–0.7 m, so it must not sit at eye level in the close-up.
- **Radiator under the sill.** It should sit 60 mm above the floor, 25 mm off the wall and 50 mm below the sill board.
  It needs feed and return risers, which run through every floor in the same corner.
- **Street.** Asphalt belongs on a 5.5 m drive along the entrances (two lanes for a nine-storey block), 3.5 m
  secondary drives and small pads. Sidewalks are 0.75–1.5 m with 0.15 m curbs that drop to ≤ 0.04 m where a route
  crosses a drive. Bins go 20–100 m from the entrances and at least 20 m from windows and play areas. Parking stays
  10 m from windows. A dead-end drive needs a 12 × 12 m turning area. Light levels are low: 2–4 lx on drives, 6 lx at
  the entrance.
- **Vehicles.** A VAZ-2101 needs about a 4.9 m centreline radius and a GAZ-53 refuse truck about 7.2 m. At those
  radii the swept width grows by the off-tracking, R − √(R² − wheelbase²). That is 0.65 m for the car at 4.9 m and
  1.02 m for the truck at 7.2 m.
- **Vehicle path widths.** `SceneGeometry::LayoutPath::width` is the swept envelope (interfaces.h), so a car or
  truck path's minimum width is the vehicle width plus a 0.2 m margin each side (2.0 m and 2.8 m). The turning
  check adds off-tracking on curves. Lane and drive widths (R-56) belong to the carriageway the street track
  builds, so its own test checks them. layoutcheck only checks that the swept envelope is free.

## 5. Gaps and uncertainties

- SNiP II-L.1-71 (the norm the block was actually designed to) could not be read in full; only its 2.5 / 2.7 m
  ceiling clause was confirmed. Its kitchen-area rule is not confirmed.
- GOST 6629-88 leaf sizes and GOST 11214-86 window sizes are in drawings that the online copies do not render.
- No primary source was found for period refrigerator sizes or the GAZ-53 turning radius.
- The NKBA PDF refused automated fetching; its figures come from a secondary summary and are a foreign (US) guideline.
- Lux targets (R-60) cannot be measured by the renderer. They inform the review only.
