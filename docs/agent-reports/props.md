# Props agent report

## What
- `src/geometry/scenery_props.cpp`: `sw::geo::BuildProps(cfg, site, b, scene)`. Builds everything in world space and resets `b.xf`, `b.panel`, `b.facade` and `b.flags`. It restores `b.maxCell` when it finishes.
  - **Street lamps**: `[scenery] lamps` (4) lit lamps. Each has:
    - a flanged base sleeve and an 8 m tapered rusty pole
    - a curved Tube arm reaching 1.45 m out over the nearest path
    - a cobra-head housing tilted 6 degrees, with its bottom face set to VF_NO_SNOW
    - an emissive MAT_LAMP lens quad (VF_NO_SNOW)

    One PointLight per lamp sits 0.3 m below the lens.

    The pole goes 0.8 to 1.3 m beside a path. It must pass `!SiteBlocked(.., 0.75)`, stay at least 2.5 m from footprints, and keep clear of other props.

    Lamp 0 is placed so its pool reaches the playground (arm tip 10 to 14 m away; it ends up 13.0 m). The other lamps go to the main-block entrance farthest from any lamp, about 7 m from it, with at least 17 m spacing (relaxed step by step if needed). Result: lights at x = -35, -26.8 (playground), -4 and 19. The closest pair is 21 m apart, so pools alternate with dark gaps.

    A 5th, **broken** lamp stands at the east end of the garage row. It leans 4.5 degrees, has a rust plate instead of a lens, and has no light.
  - **Playground** at `site.playground`:
    - a raised MAT_DIRT patch of 10x8 m, with two ragged lobes
    - a 3.2 m climbing dome of 4.4 cm pipe (10 meridians, one bent, 3 rings, ground ring, apex hub)
    - an A-frame swing: one intact swing with rigid hangers and a board, plus one bent seatless bar and a snapped stub
    - a slide with ladder, platform, guards and a chute, all with VF_NO_SNOW undersides
    - a small carousel with a VF_NO_SNOW underside disc

    Marker `"playground"` sits at its centre with normal +Y.
  - **Benches**: `bench_count` (3) benches with concrete L-legs, 3 wooden seat slats and 2 backrest slats. The second bench is missing its middle seat slat. Each is placed near a main-block entrance, 3 to 6 m out and beside the path.

    If a keep_clear corridor blocks an entrance, the bench falls back to a neighbouring entrance. All 3 were placed.
  - **Garage row**: `garage_count` (8) lock-ups, each 3.2 x 6 x 2.4 m. They have:
    - corrugated end and back walls (repeated thin ribs)
    - posts and a lintel
    - two ribbed door leaves per garage with per-garage paint seed. One leaf is ajar 24 degrees, with a floor slab inside.
    - MAT_ROOF roofs that sag 4 to 15 cm (quad grid), a VF_NO_SNOW ceiling, and fascia lips

    The row stands on the -Z edge of the courtyard (back wall at `courtyard.z0 + 1.5`). It is centred near the playground's x and avoids paths and keep_clear.
  - **Fence**: sagging railing fences continue the row's back line on both sides. They have leaning posts (one pushed over), 3 catenary rails, and pickets, some of them missing or bent.
  - **Mounds**: 8 lumpy polar-heightfield MAT_DIRT mounds whose rims sit 3 cm below ground. They are at the garage ends and in front of one door, at the playground corners, and beside the entrances and the drive lane.
- `tools/propstest.cpp` builds the real blocks, runs `ComputeSite` and then `BuildProps`. It checks:
  - NaNs, unit normals, index range, degenerate triangles and winding (all three vertex normals)
  - material ids, seed range and flags
  - light colour, range and intensity, and that exactly one light is on flicker channel 1
  - the `"playground"` marker
  - no vertex inside a footprint, and no ground-level vertex on a path
  - MAT_LAMP vertices have VF_NO_SNOW

  It writes 7 BMPs to `build-props/`.

## Counts (current cfg)
40,558 vertices and 25,933 triangles. 4 lights and 1 marker. 555 vertices have VF_NO_SNOW. Most of the geometry is rust_metal (35.6k vertices). propstest: OK, no warnings. geomtest also links with the full scene.

## Lamp settings (new `[scenery]` keys)
| Key | Value | Notes |
|---|---|---|
| `lamp_range` | 22 | |
| `lamp_intensity` | 60 | |
| `garage_count` | 8 | |
| `garage_side` | 1 | |
| `prop_seed` | 1958 | |
| `garage_line_z` | (not set) | Optional, overrides the row's z |

Colour is (1.0, 0.5, 0.15). Flicker channel 1 is on the playground lamp at (-26.8, 7.66, -24.0); the other lights are -1.

## Previews
All in `build-props/`, each as a .bmp with a .png copy:
- `props_top`, `props_top_near`
- `props_side`
- `props_playground`
- `props_garages`
- `props_lamp`, `props_lamp_under`

## Issues / notes
- **Garages are off camera.** The ground agent's courtyard is now 230 m deep, so the -Z edge is at z = -67.5 and the garages sit at z -66 to -60. That is outside every scripted shot; they only show in free-roam. Setting `garage_line_z = -40` (for example) would bring them into the establishing shot's foreground.
- **Two dirt patches at the playground.** The ground agent also lays a 14x10 packed-earth patch under it (`playground_size`). Mine is a 3 cm raised 10x8 m patch on top.
- **Arm into a corridor.** The playground lamp's arm reaches about 0.8 m into the keep_clear corridor (-48,-50)-(-26,-18) at 8 m height. Its pole is outside the corridor.
