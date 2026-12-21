# Texture sets: room for every scan (Milestone 2 contract)

## Why

The owner (2026-12-18): the building walls, the cars and the snow are "very subpar textures"; the concrete on the ground
(the `asphalt_02` scan) is the standard everything must reach. That needs more scans than the engine had room for:
`TEXSET_COUNT 4`, three maps each, in descriptor slots 8..19 of a 32-slot heap. The owner approved ten more CC0 Poly
Haven sets, each with a height map (`assets/third_party/polyhaven/CREDITS.md`). This contract gives them a place, a way
for shaders to reach them, the two helpers every scanned material will need, and a loader that does not make startup
pay for the larger set.

No material uses the new sets yet: the tracks do that next (shading: snow, street: cars, facade panels). This change
alone leaves every picture byte-identical (measured below).

## References

- Inigo Quilez, "Texture repetition" (https://iquilezles.org/articles/texturerepetition/): breaking a tiled texture's
  repeat by giving each tile a random offset and orientation, and why a plain random rotation shows seams inside one
  surface. Here the variation is per object (one seed per panel, car or snow bank), so there is no seam to hide inside
  a surface; the article is the reason the orientation set is restricted for scans with a direction (below).
- Andrey Mishkinis, "Advanced Terrain Texture Splatting" (https://www.gamedeveloper.com/programming/advanced-terrain-texture-splatting):
  the standard height-based blend, where the layer whose height plus weight is higher wins inside a transition band.
  Its weight is not exactly 0 or 1 at the ends of the mask; HeightBlend below keeps the idea and makes the limits exact.
- Poly Haven asset API (https://api.polyhaven.com/info/<id> and /files/<id>): names, authors, and the published MD5 and
  size of every 2k PNG, which match the files on disk (`assets/manifest.json` carries them for `tools/fetch_assets.py`).
- Microsoft, HLSL SM 6.6 dynamic resources (https://microsoft.github.io/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.html):
  `ResourceDescriptorHeap[i]` and that a non-uniform index needs `NonUniformResourceIndex`, which `texsets.hlsli`
  applies. That unloaded sets read 0 rests on the engine's null SRVs (`Renderer::Init`), not on this page.

## Slots and maps

`src/shared/texset_shared.h` (included by `shader_shared.h`, compiled by C++ and HLSL):

| Slots | Use |
|---|---|
| 0..7 | fixed: vertices, materials, lights, sun shadow, HDR, sky, depth, lamp shadow |
| 8..18 | reserved, unused (the old texture sets); keep the null SRV |
| 19 | `SLOT_AA_GLOW`: the light the multisample resolve keeps out of the picture, for bloom |
| 20..26 | fixed: bloom 1/4, 1/16, lamp shadow data, bake, PPR winner map UAV/SRV, HDR UAV |
| 27..31 | free |
| 32..159 | texture sets: set s, map k at `TexSetSlot(s, k) = 32 + 4 s + k`, s < `TEXSET_MAX` = 32 |

`SLOT_COUNT` = `SLOT_TEXSET_END` = 160.

| Map k | Name | Format | Source |
|---|---|---|---|
| 0 | `TEXMAP_ALBEDO` | R8G8B8A8_UNORM_SRGB | `<set>_diff_2k.png` |
| 1 | `TEXMAP_NORMAL` | R8G8B8A8_UNORM | `<set>_nor_gl_2k.png` (OpenGL: +green = +bitangent) |
| 2 | `TEXMAP_ARM` | R8G8B8A8_UNORM | `<set>_arm_2k.png` (r occlusion, g roughness, b metal) |
| 3 | `TEXMAP_HEIGHT` | R16_UNORM | first channel of `<set>_disp_2k.png`; 1x1 texel 0.5 when the set has none |

| Id | Name | Scan | Intended use |
|---|---|---|---|
| 0 | `TEXSET_PRECAST` | precast_concrete_wall | facade panels (today) |
| 1 | `TEXSET_CONCRETE` | concrete_wall_008 | cast concrete (today) |
| 2 | `TEXSET_RUST` | rusty_metal_02 | railings, poles (today) |
| 3 | `TEXSET_ASPHALT` | asphalt_02 | the road: the standard (today) |
| 4 | `TEXSET_SNOW_02` | snow_02 | fresh, wind-rippled snow |
| 5 | `TEXSET_SNOW_03` | snow_03 | trodden snow |
| 6 | `TEXSET_ASPHALT_SNOW` | asphalt_snow | packed snow on asphalt |
| 7 | `TEXSET_CONCRETE_PANELS` | concrete_panels | panels with joints |
| 8 | `TEXSET_PRECONCRETE` | preconcrete_wall_001 | precast wall panel |
| 9 | `TEXSET_CONCRETE_006` | concrete_wall_006 | stained cast concrete |
| 10 | `TEXSET_RUSTY_PAINT` | rusty_painted_metal | car bodies, bins, gates |
| 11 | `TEXSET_SHUTTER` | painted_metal_shutter | garages, kiosks |
| 12 | `TEXSET_METAL_PLATE` | metal_plate | bumpers, manholes, steps |
| 13 | `TEXSET_CORRUGATED` | rusty_corrugated_iron | sheds, fences |

`[textures]` in `data/scene.cfg` lists `set0`, `set1`, ... in id order; the first missing key ends the list, set0..set3
are required (`TEXSET_COUNT`), at most 32 are read. A material's `tex` must be below the number loaded, else it falls
back to its flat tint with a warning. Sets past the loaded ones keep the null SRV and read 0.

Shaders reach a set through `shaders/texsets.hlsli` (included by `common.hlsli`): `TexSetAlbedo`, `TexSetNormalMap`,
`TexSetArm`, `TexSetHeight`, and `TexSetMap` / `TexSetHeightMap` for SampleGrad or SampleLevel.

## ScanUv: a different crop for every object

`ScanUvFrame(seed, flags)` turns `Vertex.seed` into one of eight orientations (four quarter turns, each optionally
mirrored) and a crop offset in [0, 1)². `ScanApply(frame, uv)` applies it; `ScanUv(uv, seed)` is the all-on shortcut.
The seed's bits go through an integer hash (lowbias32), so the CPU test and the GPU agree bit for bit, and neighbouring
seeds give unrelated orientations.

`ScanNormal(frame, n)` turns a normal-map sample into the surface's frame. In the normal map's own axes (u, -v) the uv
map is Me = S M S with S = diag(1, -1); a height field's gradient pulls back through Me^T, so the tangent-space xy is
Me^T n.xy and z is unchanged. `texsettest` checks it against a finite difference of a height field seen through
`ScanApply`, for all eight orientations: worst error 1.7e-5 (float rounding; a wrong sign would be about 0.1).

Flags: `SCAN_ALL` for surfaces without a "down" (snow tops, ground, car roofs); `SCAN_UPRIGHT` (mirror and offset, no
turn) for scans with gravity in them: rain streaks, formwork boards, rust runs. A quarter turn would run those sideways.

## HeightBlend

`HeightBlend(hA, hB, mask, contrast)` is B's weight over A:
d = (2m - 1) + 2 min(m, 1 - m) (hB - hA), weight = saturate(0.5 + c d), m = saturate(mask), c = max(contrast, 0.5).
The height difference decides where the mask is undecided and fades out toward the mask's ends, so mask 0 gives exactly
0 and mask 1 exactly 1 for any heights, the weight never falls as the mask rises (because |hB - hA| <= 1), and swapping
the layers mirrors it. Snow then fills the panel scan's hollows first and its ridges show through last.

## Loading and the decoded-texture cache

- Every image decodes on worker threads (up to 16) while `BuildScene` runs. 16-bit colour PNGs round to 8 bits
  ((v * 255 + 32767) / 65535); albedo stays sRGB-encoded; height keeps 16 bits from the first channel. WIC's 16-bit
  gray to RGBA converter changes the values, so gray PNGs are copied as stored. Each of the six source formats was
  checked against an independent zlib decode of the PNG: 0 differences (8-bit RGB, 16-bit RGB, 16-bit RGBA, 16-bit gray,
  16-bit gray + alpha, 16-bit RGB height).
- **Cache.** After a decode, the full mip chain is written to `<exe dir>/texcache/<fnv64>_<name>.swtex` (gitignored).
  The key is the source's absolute path, size and last-write time, the encoding and `kTexCacheVersion`; the full key is
  stored in the file and compared on read, the file ends with the magic again, and it is written to a temporary name
  and renamed, so a collision, a crash or two runs at once can only cause a re-decode, never a wrong image. Bump
  `kTexCacheVersion` whenever a decoder's output changes. Stale files (a source changed) are not deleted; the folder can
  be removed at any time.
- **Upload during the build.** A thread waits for the workers and uploads the textures while the main thread builds the
  scene; the main thread touches the renderer only after joining it. The staging buffer is 256 MB, refilled in batches,
  and each image's CPU copy is freed once staged, so the peak is about 1.3 GB instead of 2 GB.

## Measured (RTX 5070, 1600x900, `hero_closeup`, 2026-12-18 about 7:20 PM CT)

`review/perf/texsets_startup/*.log`. Main = origin/main (629505c code), 4 sets; this branch, 14 sets.

| | images ready | textures uploaded | main thread waits after BuildScene | tail after BuildScene | startup |
|---|---|---|---|---|---|
| main, 3 runs | ~0.29 s (13 decodes) | 98-116 ms, after BuildScene | ~2 ms | 138-159 ms | 6.98, 7.14 s (11.0 s on a loaded run) |
| this branch, cold cache | 0.89 s (53 decodes) | 311 ms, during BuildScene | 0 ms | 58 ms | 10.7 s (loaded run, BuildScene 10.3 s) |
| this branch, warm cache, 3 runs | 0.065-0.115 s (53 reads) | 187-542 ms, during BuildScene | 0 ms | 47-55 ms | 6.96, 7.01 s (8.1 s on a loaded run) |

- Startup is bound by `BuildScene` (5.5-10 s, varying with load on the PC). The coordinator's "6.3 s decoding 13 images"
  was the time until the main thread asked for the images, after BuildScene: the decodes themselves take about 0.3 s.
- With 14 sets the texture work is entirely hidden behind BuildScene, cold or warm, and the time after it falls from
  about 145 ms to about 50 ms, so startup is about 0.1 s shorter than main's with 3.5 times the texture data.
- Texture VRAM: 1004.9 MB for the 14 sets (56 images) + 21.4 MB sky = 1026.2 MB (main: about 277 MB). The cache on
  disk: 1.1 GB.

## Byte-identical check

`review/perf/tools/lookdiff.py`, the 20 review views of `review/perf/review_views20.txt` at 1600x900, 5 warm-up frames:
origin/main (variant `main-tex`, 4 sets) against this branch (variant `texsets`, all 14 sets loaded, cache warm):
**max channel difference 0 on all 20 views, 0 pixels changed** (`review/perf/look_texsets/look.json`,
2026-12-18 7:40 to 7:46 PM CT). The new sets are loaded and bound, but no material samples them yet.

## The building-part sets, 14-20 (2026-12-19, claude-2)

The scans `review/qa/building_inventory.md` asked for, downloaded with the owner's yes, are now sets 14-20 and required at
load like the others: `wood_peeling_paint_weathered` (14, painted joinery), `weathered_pvc_tank` (15), `plywood` (16),
`tarred_gravel` (17, ruberoid roofs), `concrete_floor_worn_001` (18, treads and landings), `dirt` (19), `cotton_jersey` (20).
All seven ship a height map. `tools/texsettest.cpp` now names every set and `static_assert`s that its list is as long as
`TEXSET_COUNT`, so the next set cannot be added without the test.

The 4k `preconcrete_wall_001` maps stay on disk unused: the panel walls moved off set 8 (it is painted concrete; its paint
flakes were the "polka dots", claude-3, 2026-12-19).

Measured (RTX 5070, 1600x900 `street_overview`, warm cache, 3 paired launches, `review/perf/ab/t2load/`; main's C++ with
14 sets against the same with 21, both before #66's BC5/BC4):

| | images ready | textures uploaded | after BuildScene | texture VRAM |
|---|---|---|---|---|
| 14 sets | 70-83 ms | 202-234 ms (1024.6 MB) | 315-434 ms | 1026.2 MB |
| 21 sets | 99-108 ms | 290-328 ms (1547.7 MB) | 319-366 ms | 1555.2 MB |

The extra texture work is hidden behind `BuildScene` (8-12 s on a loaded PC), so startup does not change. Picture:
`review/perf/tools/lookdiff.py` on the 20 review views, max channel difference 0 and 0 pixels changed on every view
(`review/perf/look_texsets2/`): no material samples the new sets yet.

## Limits and next steps

- 1 GB of uncompressed RGBA8 is the price of byte-identity with today's four sets. Block compression (BC7 albedo and
  ARM, BC5 normal, BC4 height) would cut it to about 0.3 GB, but changes every texel; it belongs with the material work
  that changes the pictures anyway, encoded once into the cache.
- The cache never deletes stale files.
- ScanUv varies per object, not within a surface: a very large surface still shows the scan's own repeat.

## Ingenuity

- **Reuse:** `src/shared/texset_shared.h` gives every scanned material one shared vocabulary: `TexSetSlot`, `ScanUvFrame`/`ScanNormal` driven by the `Vertex.seed` every mesh already carries, and `HeightBlend` reading the new `TEXMAP_HEIGHT` maps; the snow (shading), car (street) and panel work and `tools/review/texqa.py` (qa) all build on it, and `tex_cache.h` serves any future decoded asset.
- **Shortcut:** Avoided the shortcut of quadrupling texture decoding at startup and of rotating every scan freely; a quarter turn breaks for scans with gravity in them (rain streaks, formwork), so `SCAN_UPRIGHT` keeps down down, and the uncompressed RGBA8 storage (1 GB VRAM) breaks once more sets arrive, where block compression is the planned replacement.
- **How did they:** Fourteen 2k scan sets with height maps load with startup about 0.1 s shorter than main's four (tail after BuildScene 50 ms vs 145 ms), the 20 review views stay byte-identical, and `texsettest` proves ScanNormal against a finite difference (worst 1.7e-5) and the 8 orientations evenly used (9816-10213 per 80000 seeds).
