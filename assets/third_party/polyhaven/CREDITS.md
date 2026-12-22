# Third-party assets

All assets in this folder come from Poly Haven (https://polyhaven.com) and are released under CC0 1.0 (public domain). They are free to use for any purpose; credit is a courtesy Poly Haven requests.

- Precast Concrete Wall (`precast_concrete_wall`) by Dimitrios Savva - https://polyhaven.com/a/precast_concrete_wall
- Concrete Wall 008 (`concrete_wall_008`) by Dario Barresi, Charlotte Baglioni - https://polyhaven.com/a/concrete_wall_008
- Rusty Metal 02 (`rusty_metal_02`) by Rob Tuytel - https://polyhaven.com/a/rusty_metal_02
- Asphalt 02 (`asphalt_02`) by Rob Tuytel - https://polyhaven.com/a/asphalt_02
- Overcast Soil (Pure Sky) (`overcast_soil_puresky`) by Jarod Guest, Sergej Majboroda - https://polyhaven.com/a/overcast_soil_puresky

Milestone 2 sets (added 2026-12-18; authors from https://api.polyhaven.com/info/<id>). Each ships a height map,
`<id>_disp_2k.png`, which the engine loads as the set's fourth map (R16, first channel; `src/shared/texset_shared.h`):

- Snow 02 (`snow_02`) by Rob Tuytel - https://polyhaven.com/a/snow_02
- Snow 03 (`snow_03`) by Rob Tuytel - https://polyhaven.com/a/snow_03
- Asphalt Snow (`asphalt_snow`) by eye-candy.xyz - https://polyhaven.com/a/asphalt_snow
- Concrete Panels (`concrete_panels`) by Amal Kumar - https://polyhaven.com/a/concrete_panels
- Preconcrete Wall 001 (`preconcrete_wall_001`) by Dimitrios Savva (photography), Rico Cilliers (processing) - https://polyhaven.com/a/preconcrete_wall_001
- Concrete Wall 006 (`concrete_wall_006`) by Charlotte Baglioni (photography), Dario Barresi (processing) - https://polyhaven.com/a/concrete_wall_006
- Rusty Painted Metal (`rusty_painted_metal`) by Amal Kumar - https://polyhaven.com/a/rusty_painted_metal
- Painted Metal Shutter (`painted_metal_shutter`) by Charlotte Baglioni (photography), Rico Cilliers (processing), Dario Barresi (baking) - https://polyhaven.com/a/painted_metal_shutter
- Metal Plate (`metal_plate`) by Rob Tuytel - https://polyhaven.com/a/metal_plate
- Rusty Corrugated Iron (`rusty_corrugated_iron`) by Charlotte Baglioni - https://polyhaven.com/a/rusty_corrugated_iron

All ten are CC0 1.0. The files are 2048x2048 PNGs in mixed formats (8-bit RGB; 16-bit RGB or RGBA; height maps 16-bit
gray, gray + alpha or RGB); `src/engine/image_io.cpp` reads every one of them.

Added 2026-12-19 for the building inventory (`review/qa/building_inventory.md`, `docs/agent-reports/quality-review.md` section 10), 2k PNG maps `<id>_{diff,nor_gl,arm,disp}_2k.png`, all CC0 1.0:

- Wood Peeling Paint Weathered (`wood_peeling_paint_weathered`) by Rob Tuytel (Processing), Dimitrios Savva (Photography) - https://polyhaven.com/a/wood_peeling_paint_weathered
- Tarred Gravel (`tarred_gravel`) by Dimitrios Savva - https://polyhaven.com/a/tarred_gravel
- Concrete Floor Worn 001 (`concrete_floor_worn_001`) by Dimitrios Savva (Photography), Rico Cilliers (Processing) - https://polyhaven.com/a/concrete_floor_worn_001
- Dirt (`dirt`) by Charlotte Baglioni - https://polyhaven.com/a/dirt
- Plywood (`plywood`) by Rob Tuytel - https://polyhaven.com/a/plywood
- Weathered Pvc Tank (`weathered_pvc_tank`) by Amal Kumar - https://polyhaven.com/a/weathered_pvc_tank
- Cotton Jersey (`cotton_jersey`) by colormass (Photography), Rico Cilliers (Processing) - https://polyhaven.com/a/cotton_jersey

Added 2026-12-21 for the yard's old trees (owner approved), 2k PNG maps as above, CC0 1.0, 1.00 m tile:

- Bark Willow (`bark_willow`) by Dimitrios Savva (Photography), Dario Barresi (Processing) - https://polyhaven.com/a/bark_willow

Also the 4k maps of Preconcrete Wall 001 (`preconcrete_wall_001_*_4k.png`, same authors as above): the only whole-panel scan at 1 mm per texel.

From ambientCG (CC0 1.0), unpacked from `SurfaceImperfections008_2K-PNG.zip` (colour, OpenGL normal, opacity only; the archive's scene files are not kept):

- Surface Imperfections 008 (`SurfaceImperfections008`), glass grime overlay - https://ambientcg.com/view?id=SurfaceImperfections008

It is not in `assets/manifest.json` yet: `tools/fetch_assets.py` fetches single files, and ambientCG serves a zip. On a fresh checkout, download https://ambientcg.com/get?file=SurfaceImperfections008_2K-PNG.zip (39,130,889 bytes) and unpack `SurfaceImperfections008_2K-PNG_{Color,NormalGL,Opacity}.png` into `assets/third_party/ambientcg/SurfaceImperfections008/`. Then run `python -I tools/make_glass_grime.py`: it makes texture set 21 (`assets/third_party/ambientcg/glass_imperfections/`, `TEXSET_GLASS_GRIME`) from those three maps, the opacity map as the set's height slot, plus a flat ARM map.
