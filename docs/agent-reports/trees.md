# Trees agent report

Files: `src/geometry/scenery_trees.cpp` (BuildTrees, plus `PlaceTrees` which treetest also calls), `tools/treetest.cpp`,
new `[scenery]` keys `tree_height_min = 8`, `tree_height_max = 16`, `tree_pollards = 2` in `data/scene.cfg`.

## Approach
- **Skeleton first, then mesh.** Each tree is grown as polylines with radii, its triangle cost is counted, and it is regrown
  from the same seed with fewer fine twigs (and, if that is not enough, one level fewer) until it fits its share of a 240k
  budget. Only then is it emitted as `MeshBuilder::Tube`s: 8 sides on trunks, 6–7 on leaders and limbs, 5 on branches,
  4 on twigs. Every branch is one Tube with a random `vStart`, so the bark uv runs continuously along it. `b.seed` is
  set per tree.
- **Recursive branching:** trunk, then up to 4 levels. Branches start 25–70° off the parent. Each new child turns
  ~137.5° (± jitter) around the parent, and children that would point straight down are folded sideways. Each branch
  bends up (tropism) and sags under its own length, so long birch limbs arch and then droop. Gnarl comes from bending
  around a slowly drifting axis. Radii follow a da Vinci-like ratio of the parent's local radius, scaled by the child's
  relative length. Branches never start thinner than 1.3–1.5 cm; tips taper to 5–7 mm. The base has a radius flare plus
  3–5 buttress roots that dip into the ground.
- **Kinds:**
  - Birch: slender, leaning 2–7°, drooping hanging twigs.
  - Linden/poplar: an `upright` 0..1 setting; the trunk splits into 2–4 co-dominant leaders (a vase crown), rounder for
    linden and steeper for poplar.
  - Pollard: a 3.6–5.4 m topped trunk with capped cuts, knobbly "fists" (lumps plus burls) on the top and on 2–4 stubby
    limbs, bundles of 10–18 straight water shoots, and epicormic tufts lower on the trunk.
- **Placement:** rows run along each verge every 6–12 m with jitter. The verge in front of the main block is 3 m wide,
  and the drive lane plus the 2.5 m footprint rule leave no room in it. So the row moves outward to the first free line
  (about z = -11..-12), giving a row of trees along the drive lane. The main block's courtyard side is filled first, at
  most `trees/7` trees go elsewhere, and about a quarter go into the open courtyard in front of the main block.
- **Rules:** `SpotOk` rejects:
  - spots blocked by `SiteBlocked(..,1.5)`. That includes the `keep_clear` camera corridors, since ComputeSite adds them
    to paths;
  - spots within 2.5 m of a footprint, 4 m of the playground or 4 m of an entrance, or in a 3 m × 12 m corridor in front
    of each door;
  - spots within 5.5 m of another tree.
- **Wall clip (the coordinator's fix):** every growth step tests the footprint grown by 0.3 m, below roofY + 1 m. A step
  that would go in is bent away (toward the nearest side, plus up). If it still goes in, the branch stops there and its
  recursion ends. The `[trees]` log line counts both.

## Counts (current scene.cfg, seed 7)
- 14 trees (2 pollarded), **160,383 triangles**, 320,467 vertices (Tube emits 4 vertices per quad).
- Heights 7.7–14.2 m. The two pollards are ~7.7–8.2 m including shoots; the rest are 10–14 m.
- 17 branch steps were bent away from walls; none had to be stopped.
- Stress runs with `treetest --cfg` on a copy with trees = 40: 202,679 triangles, OK; with trees = 6: 82k, OK.
- `scenerytest` (the ground agent's tool), built in build-trees: passed (0 failing checks), including inside_footprint.
- /W4 warning-clean.

## treetest
It validates:
- unit normals, NaN/Inf, index range, winding `cross(b-a,c-a)·n > 0`;
- MAT_BARK only, and seed in 0..1;
- tree count equals `[scenery] trees`, total triangles < 250k, heights within 5–17.5 m;
- trunk placement rules;
- no stray low geometry more than 1.6 m from a trunk;
- **no bark vertex inside any footprint below its roof**.

It exits 1 on failure and 2 on setup errors. If scenery.cpp isn't linked, `/alternatename` fallbacks supply a stand-in
site. It writes `build-trees/trees_side.bmp`, `trees_gallery.bmp` (each tree alone, assigned by its per-tree seed) and
`trees_plan.bmp`.

## What the previews show
- Side and gallery views look like real bare trees, not lollipops or ferns:
  - lindens and poplars have a forked vase crown with dense fine twigs;
  - birches are slender and leaning, with limbs that arch and then droop into hanging twigs;
  - pollards are stout, slightly crooked stumps topped by a fan of straight whips, which looks eerie in silhouette.
- Plan view: a row of six trees along the outer edge of the drive lane in front of the main block, a gap at x ≈ 0..16
  (the hero-window keep_clear corridor), two trees behind the main block, and the rest scattered in the front courtyard
  away from the playground and the keep_clear rectangles.

## Issues / notes
- Twigs are thicker than real ones (1.3–1.5 cm minimum, per the brief). That is fine at fog distance; up close the
  crowns read slightly coarse.
- Bark is a single material: birches cannot be white unless shading uses `seed` or the coordinator adds a birch tint.
  The tree kind is not encoded in the vertex.
- The coordinator's 668 in-building vertices came from an earlier placement, which had five trees on the back verge. The
  current placement plus the wall clip yields 0. Both treetest and scenerytest check this now.
- ~320k vertices of bark are a big share of the AO bake cost. If AO bake time becomes a problem, lower `trees`, or the
  budget constant `kTriangleBudget`.
