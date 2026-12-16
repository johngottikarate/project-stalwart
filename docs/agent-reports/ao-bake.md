# AO bake agent report

Files: `src/geometry/ao_bake.cpp` (new), `tools/aotest.cpp` (new), `src/geometry/ao_bake.h` (comments only).

## Algorithm

`BakeAmbientVisibility(Mesh&, const AoSettings&)`:

1. **Triangles.** Index triples that are out of range, non-finite or zero-area (|e1 x e2|^2 <= 1e-24) are skipped. The rest are stored as `v0, e1, e2` (36 B) for Moller-Trumbore.
2. **BVH.** Binned SAH with 12 bins. All three axes are binned in one pass. Cost model: traversal 1, triangle 1. Leaves hold at most 4 triangles, and SAH may stop earlier. Nodes are 32 B in one depth-first array: left child = node + 1, right child index stored, leaf = first triangle + count. Triangles are reordered into leaf order.
   - Fallbacks: if SAH finds no split (identical centroids) or a side is empty, the node splits at the object median, ordered by centroid then index. Below depth 96 the build always uses median splits, which bounds the depth.
   - Threading: subtrees of 32 k+ triangles in the top 5 levels are built on their own threads into private arrays. They are spliced back in a fixed order, so the layout is the same for any thread count.
3. **Dedupe.** Each vertex gets a key from its position quantised to 0.1 mm and its normalised normal quantised to 1e-4. Keys go into an open-addressing table, inserted serially in vertex order. Each distinct key is ray cast once, using its first vertex, and the result is copied to every vertex with that key.
4. **Rays.** `rays` samples per vertex:
   - Hammersley set `((i+0.5)/N, radical-inverse2(i))`, Cranley-Patterson rotated by two hashes of the quantised key.
   - Mapped to a cosine-weighted hemisphere around the vertex normal (`r = sqrt(u)`, `z = sqrt(1-u)`).
   - Origin = `pos + normal * normalOffset`. No time seeds.
   - Seeding by key rather than by vertex index makes each result depend only on that vertex's own data. The output is therefore independent of vertex order and thread count.
5. **Traversal.** Precomputed inverse direction slab test, with a 1.0000004 safety factor so flat boxes are not culled. Children are visited nearest first, with an explicit 192-entry stack that also stores each node's entry distance; pops beyond the current closest hit are culled. Moller-Trumbore uses a barycentric epsilon of 1e-5, which closes cracks along shared edges. tmin is 1e-5. Scalar code (no SSE needed).
6. **Threads.** `std::thread` workers, `hardware_concurrency()` when `threads = 0`. Distinct keys are handed out in chunks of 256 from an atomic counter. Each worker writes only its own result slots.

## Weighting choice

`ao = 1 - (1/N) * sum w(t_i)`, where `w(t) = 1 - (t/maxDistance)^2` for the **closest** hit and 0 for a miss.

- Near occluders count almost fully, and occluders near the 8 m limit fade out. This avoids a visible shell where a facade enters the search radius, which matters in a courtyard about 8 m deep.
- Cosine-weighted sampling already includes the Lambert term, so a plain mean is the right estimator.
- The falloff needs the closest hit, so the default path uses ordered closest-hit traversal with a shrinking tmax. The any-hit path costs about the same here: 1.04 s vs 1.06 s at 1 M vertices.
- A test-only hook, `sw::geo::BakeAmbientVisibilityTest(mesh, settings, distanceFalloff, size_t* uniqueKeysOut)`, is defined in `ao_bake.cpp` and declared in `aotest.cpp`, because `AoSettings` is fixed. With `distanceFalloff = false` it runs an any-hit occlusion query with early-out and returns the plain cosine-weighted unoccluded fraction.
- With the falloff on, the mean ao on the test city is 0.79, against 0.68 without it.

## Tests (`build-ao/aotest.exe`, 25 checks, 0 failures, about 2.9 s)

| # | Case | Result |
|---|---|---|
| 1 | Vertex on a 200 m open plane | 1.0000 with and without falloff (every plane vertex is open) |
| 2 | Floor + wall inner corner, falloff off | Normal on the 45° bisector: analytic **1/sqrt(2) = 0.7071**. Measured 0.7083 (1 vertex, 48 rays), 0.7087 (64-vertex mean, 1024 rays). Floor normal at the wall foot: analytic **0.5**, measured 0.5001 |
| 3 | Inside a closed 2 m box | 0.0000 exactly (falloff off). With falloff 0.045 / 0.023, below the bound (3.5/8)^2 = 0.19 |
| 4 | Ground under a 4x4 m slab 0.3 m up | Analytic view factor 1 - 4 F(2, 2, 0.3) = 0.0181. Measured 0.0137 (falloff off), 0.0189 (falloff on), 0.026 (default 48 rays) |
| 5 | threads = 1 / 28 / 3 / 0 | Bitwise identical (memcmp). Same vertex in a reordered mesh gives the same value. A triangle-free mesh gives 1. An empty mesh is handled |
| 6 | City-like mesh (subdivided boxes + canopies + ground + 300 thin tubes), 48 rays, 28 threads | See timings below |

About the coordinator's "≈ 0.75 ± 0.05" for the corner: with cosine weighting the exact value depends on the normal. A bisector normal gives 0.7071, which is inside the window, and the test also checks the window. A floor normal gives 0.5. Uniform hemisphere weighting would give 0.5 for both.

## Timings (i7-14700F, 28 threads, Release)

| Mesh | BVH build | Bake | Total |
|---|---|---|---|
| 1.03 M vertices, 1.95 M triangles, 1.95 M nodes | 0.23 s | 0.83 s | **1.06 s** (about 60 M rays/s) |
| 1.60 M vertices, 3.05 M triangles (`--big`) | 0.37 s | 1.38 s | **1.75 s** |
| 22 k vertices, threads = 1 vs 28 | | | 0.24 s vs 0.03 s |

This is about 10x under the 10 s target. Dedupe saves little on the test city, which is indexed (1 % of vertices duplicated). It will save more on flat-shaded scene geometry: a soup grid collapses 6 vertices per cell to about 1.

## Known issues

- **Vertices lying exactly on another surface's plane.** Rays into that surface start on its plane (t below tmin) and pass through. With closed solids (building boxes), the ray then hits the solid's far side and the result is correct. With a lone zero-thickness wall, light leaks at its foot; the test moves that probe 1 mm off the wall for this reason.
- **Thin tubes under the normal offset.** On tubes thinner than `normalOffset` (2 cm), rays can start outside the far side of the tube. This is harmless for 15 cm trunks.
- **Dedupe quantisation.** Vertices that differ by less than 0.1 mm in the same quantisation cell share the result of the first one. Vertices straddling a cell edge are simply baked twice.
- **Build state.** No integration issues seen: the CMake target `aotest` builds cleanly at /W4 against the current `stalwart_core`, including the other agents' current geometry files.
