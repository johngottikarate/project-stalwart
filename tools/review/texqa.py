"""texqa.py - which building parts meet the asphalt standard (Milestone 2 part 1, qa track). Standard library only.

    python -I tools/review/texqa.py [--assets DIR]                 inventory -> review/qa/building_inventory.md + .json
    python -I tools/review/texqa.py --render EXE [--assets DIR]    also render the close-ups (waits for the GPU) and
                                                                    write the contact sheets in review/qa/inventory/
    python -I tools/review/texqa.py --reanalyse                     measure the captures already in review/qa/inventory/
    python -I tools/review/texqa.py --selftest                      check the arithmetic and the parsers
    python -I tools/review/texqa.py --check-candidates              ask the Poly Haven / ambientCG APIs that every
                                                                    candidate scan still exists (network; no download)

The standard (HANDOFF.md "Milestone 2"): the asphalt is a Poly Haven photo scan (colour, normal, roughness) at about
1.5 mm per texel. A part MEETS it when (1) its material samples a scan, (2) the scan is of the part's real material,
(3) no shader replaces the scan's colour or roughness with a procedural value, (4) one texel is 1.5 mm or finer on the
surface, and (5) one object's surface is no larger than one repeat of the scan (no repeat inside an object).

Everything is derived from the code where the code says it: the MAT_* ids (src/shared/shader_shared.h), each material's
set and tile ([material.*] and [textures] in data/scene.cfg), the scan's pixels (the PNG header on disk), the per-object
uv variation and the procedural overrides (shaders/scene.hlsl and the Shade* functions it calls), and the builder's
file:line (an anchor regex per part, so the report fails loudly when a builder moves). What the code cannot say is
written in PARTS below with its reason: what the part really is, which scans fit it, its size and how close the walk
gets. The scan's physical size comes from the Poly Haven API (`dimensions`, mm), recorded in SCAN_MM.

Exit code: 0, or 1 when an anchor or a material no longer resolves (the table would be stale).
"""

from __future__ import annotations

import argparse
import datetime
import json
import math
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import swreview as sr  # noqa: E402

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import gpu_lock  # noqa: E402  the one GPU lock (re-entrant for the process tree holding it)

ROOT = sr.ROOT
STANDARD_MM = 1.5          # mm per texel: asphalt_02 at tile 3.0 m on a 2048 px scan is 1.465
SCALE_TOLERANCE = 0.25     # a scan drawn more than 25 % larger or smaller than it was captured reads as the wrong size
OUT_DIR = ROOT / "review" / "qa"
SHEET_DIR = OUT_DIR / "inventory"
RENDER_W, RENDER_H = 1600, 900

# Physical size of every scan on disk, mm (https://api.polyhaven.com/info/<id> "dimensions", read 2026-12-19).
SCAN_MM = {
    "precast_concrete_wall": 1590.0, "concrete_wall_008": 2710.0, "rusty_metal_02": 1000.0, "asphalt_02": 3000.0,
    "snow_02": 2000.0, "snow_03": 2000.0, "asphalt_snow": 2000.0, "concrete_panels": 8000.0,
    "preconcrete_wall_001": 4000.0, "concrete_wall_006": 2000.0, "rusty_painted_metal": 2200.0,
    "painted_metal_shutter": 2000.0, "metal_plate": 500.0, "rusty_corrugated_iron": 2000.0,
    "wood_peeling_paint_weathered": 760.0, "weathered_pvc_tank": 980.0, "plywood": 500.0, "tarred_gravel": 2200.0,
    "concrete_floor_worn_001": 3000.0, "cotton_jersey": 260.0,
}
# What each scan on disk shows (Poly Haven descriptions, shortened).
SCAN_IS = {
    "precast_concrete_wall": "precast concrete wall", "concrete_wall_008": "cast concrete wall",
    "rusty_metal_02": "heavily rusted bare steel", "asphalt_02": "road asphalt with coarse aggregate",
    "snow_02": "fresh wind-rippled snow", "snow_03": "trodden snow", "asphalt_snow": "packed snow on asphalt",
    "concrete_panels": "concrete panels with joints", "preconcrete_wall_001": "precast wall panel",
    "concrete_wall_006": "stained cast concrete", "rusty_painted_metal": "chipped paint over rusted steel",
    "painted_metal_shutter": "ribbed painted steel shutter", "metal_plate": "worn steel plate",
    "rusty_corrugated_iron": "rusted corrugated sheet",
    "wood_peeling_paint_weathered": "flaking enamel over softwood", "weathered_pvc_tank": "weathered off-white PVC",
    "plywood": "raw plywood", "tarred_gravel": "bitumen with embedded gravel",
    "concrete_floor_worn_001": "walked-on cast concrete", "dirt": "loose soil", "cotton_jersey": "cotton knit",
    "glass_imperfections": "dust, rain spots and smears on glass", "bark_willow": "old willow bark",
}
CONCRETE = ["concrete_wall_008", "concrete_wall_006", "precast_concrete_wall", "preconcrete_wall_001", "concrete_panels"]
RUST = ["rusty_metal_02", "rusty_corrugated_iron", "metal_plate"]
WOOD = ["wood_peeling_paint_weathered"]
# Parts whose scan the shader picks itself, whatever [material.*] says: part -> (scan, metres per repeat, file, a line
# that must still be there). A pattern that no longer matches is an error, like a builder that moved.
WX = "shaders/weathering.hlsli"
SHADER_SCANS = {
    "plinth_vent": ("metal_plate", 0.5, WX, r"return TEXSET_METAL_PLATE; // plinth vent grille"),
    "loggia_pipe": ("rusty_painted_metal", 2.2, WX, r"only downpipe[\s\S]{0,260}?return TEXSET_RUSTY_PAINT"),
    "cladding": ("painted_metal_shutter", 2.0, WX, r"TEXSET_SHUTTER : TEXSET_CORRUGATED"),
    "corrugated": ("rusty_corrugated_iron", 2.0, WX, r"TEXSET_SHUTTER : TEXSET_CORRUGATED"),
    "porch_posts": ("rusty_painted_metal", 2.2, WX, r"if \(post \|\| drip\) return TEXSET_RUSTY_PAINT"),
    "drip_edge": ("rusty_painted_metal", 2.2, WX, r"if \(post \|\| drip\) return TEXSET_RUSTY_PAINT"),
    "glass": ("glass_imperfections", None, "shaders/interior.hlsli", r"TexSetHeight\(TEXSET_GLASS_GRIME"),
}
# These functions colour the part FROM its scan, so an assignment to albedo in them replaces nothing.
SCAN_FNS = {"ShadeFrameScan", "ShadeTreadScan", "ShadePvcScan"}

# ------------------------------------------------------------------------------------------------ candidate scans
# Checked 2026-12-19 against https://api.polyhaven.com/info|files/<id> and https://ambientcg.com/api/v2/full_json
# (exists, CC0, physical size, size of the 2k PNG maps). Nothing was downloaded. size_mb: Poly Haven = diff + nor_gl +
# arm + disp 2k PNGs; ambientCG = its 2K-PNG zip. mm: physical width (None = not published).
CANDIDATES = {
    "wood_peeling_paint_weathered": ("polyhaven", 762, 22.5, "cracked, flaking dark paint over warm wood, planks"),
    "weathered_peeling_timber": ("polyhaven", 1100, 66.1, "peeling green and white paint over split grain, deep seams"),
    "tarred_gravel": ("polyhaven", 2200, 69.6, "weathered bitumen with embedded gravel, dark, gritty"),
    "concrete_floor_worn_001": ("polyhaven", 3000, 71.1, "worn grey concrete slab: scratches, chips, stains"),
    "green_metal_rust": ("polyhaven", 1000, 28.8, "painted green steel, worn, rust streaks at fasteners"),
    "blue_metal_plate": ("polyhaven", 2500, 49.3, "painted blue steel plate, scuffs, scratches, seams"),
    "dirt": ("polyhaven", 2000, 68.2, "dusty compacted earth with small rocks"),
    "plywood": ("polyhaven", 500, 30.2, "raw plywood, even linear grain"),
    "weathered_plank_siding": ("polyhaven", 1570, 61.9, "weathered dark brown board siding, nail marks"),
    "weathered_pvc_tank": ("polyhaven", 985, 60.3, "weathered off-white moulded PVC (raised bands to crop out)"),
    "cotton_jersey": ("polyhaven", 264, 74.6, "beige cotton jersey knit"),
    "terry_cloth": ("polyhaven", 367, 78.9, "terry towelling, looped fibres"),
    "SurfaceImperfections008": ("ambientcg", None, 39.1, "dirt and smear overlay, photo-based (PBRApproximated)"),
    "Carpet016": ("ambientcg", 1700, 65.7, "beige wool carpet, photogrammetry"),
}
REJECTED = {  # looked at and not recommended, with the reason
    "bitumen": "Poly Haven `bitumen` is a 20 m scan: 9.8 mm per texel at 2k, 2.4 mm at 8k",
    "PaintedWood001-009": "ambientCG painted wood sets are procedural (PBRProcedural), not scans",
    "corrugated_iron": "Poly Haven `corrugated_iron` is galvanised but corrugated; no flat galvanised sheet scan exists "
                       "on Poly Haven or ambientCG (searched 'galvanized', 'zinc', 'sheet metal')",
}


def cand_url(name: str) -> str:
    src = CANDIDATES[name][0]
    return f"https://polyhaven.com/a/{name}" if src == "polyhaven" else f"https://ambientcg.com/view?id={name}"


# What each failing part needs: the real material, then candidates best first ("disk:<set>" = already on disk).
NEEDS = {
    "painted_wood": ("painted softwood joinery with cracked, flaking enamel",
                     ["wood_peeling_paint_weathered", "weathered_peeling_timber"]),
    "pvc": ("white PVC profile / powder-coated casing", ["weathered_pvc_tank"]),
    "glass": ("window glass with dust film, rain spots and smears (a roughness and dirt overlay on the reflection)",
              ["SurfaceImperfections008"]),
    "bitumen_roof": ("bitumen roll roofing with a gravel protective layer (ruberoid)", ["tarred_gravel"]),
    "mastic": ("dark bituminous joint mastic over a sealing cord", []),
    "galvanised": ("galvanised steel sheet flashing", ["disk:metal_plate"]),
    "painted_steel": ("painted steel sheet, chipped and scuffed", ["disk:rusty_painted_metal", "green_metal_rust",
                                                                   "blue_metal_plate"]),
    "worn_concrete_floor": ("walked-on cast concrete (treads, landings, loggia floors)", ["concrete_floor_worn_001"]),
    "cast_concrete": ("cast concrete with its own crop per object", []),
    "soil": ("potting soil / compacted earth", ["dirt"]),
    "plywood": ("weathered plywood", ["plywood"]),
    "boards": ("painted or bare timber boards", ["wood_peeling_paint_weathered", "weathered_plank_siding"]),
    "profiled_sheet": ("profiled steel sheet", ["disk:painted_metal_shutter", "disk:rusty_corrugated_iron"]),
    "cloth": ("cotton garments, towels, wool rugs", ["cotton_jersey", "terry_cloth", "Carpet016"]),
    "none": ("", []),
}

# ------------------------------------------------------------------------------------------------ the parts
# A walker sees these on the blocks (block_gen.cpp), on the facade clutter (facade_life.cpp), on the hero porch the
# street track builds against the tower (street_build.cpp) and through the hero window (interior_parts.cpp).
# fields: id, group, part, file, anchor (regex, first match = the line), builder, mat, uv, extent (m: largest side of
#         one object's continuous surface), nearest (m: closest the walk gets, None = not seen from the walk),
#         real, accepts (scan sets that are the real material), need (NEEDS key), note
#   uv: "panel"   uv metres from the panel origin plus a per-panel offset (BeginPanel: uOff, vOff = 0..4 m)
#       "planar"  uv metres in block or world space: the crop shifts with position, the orientation never changes
#       "arc"     tubes: metres around and along (MeshBuilder::Tube)
P = []


def part(pid, group, name, file, anchor, builder, mat, uv, extent, nearest, real, accepts, need, note="", thin=False):
    P.append(dict(id=pid, group=group, part=name, file=file, anchor=anchor, builder=builder, mat=mat, uv=uv,
                  extent=extent, nearest=nearest, real=real, accepts=accepts, need=need, note=note, thin=thin))


BR = "src/geometry/block_roof.cpp"
BG, FL, SB, IP = "src/geometry/block_gen.cpp", "src/geometry/facade_life.cpp", "src/geometry/street_build.cpp", \
    "src/geometry/interior_parts.cpp"
# walls
part("panel", "walls", "panel face (all floors, end walls, parapet outer face)", BG, r"void PanelSlab\(", "PanelSlab",
     "MAT_PANEL", "panel", "panel_w", 1.0, "precast concrete panel", CONCRETE, "cast_concrete")
part("panel_edge", "walls", "panel edge returns (1.5 cm)", BG, r"with its 1.5 cm edge returns", "PanelSlab",
     "MAT_PANEL", "panel", 0.015, 1.0, "precast concrete panel", CONCRETE, "cast_concrete")
part("sealant", "walls", "panel joints / sealant strips", BG, r"void Seams\(", "Seams", "MAT_SEALANT", "planar",
     "seam_len", 1.0, "bituminous mastic", [], "mastic")
part("plinth", "walls", "plinth band and its top ledge", BG, r"void Plinth\(", "Plinth", "MAT_CONCRETE", "planar",
     "plinth_run", 1.0, "cast concrete plinth", CONCRETE, "cast_concrete")
part("plinth_vent", "walls", "plinth vent grille (rust, sealant or board, by hash)", BG,
     r"b_\.material = h < 0\.55f \? MAT_RUST_METAL", "Plinth", "MAT_RUST_METAL", "planar", 0.5, 1.0,
     "rusted steel grille", RUST, "none", "13 % of grilles use MAT_FRAME, 30 % MAT_SEALANT (black)")
part("vent_reveal", "walls", "plinth vent reveal", BG, r"Reveal\(w, v, pd, 0\.14f\)", "Plinth", "MAT_CONCRETE",
     "planar", 0.5, 1.0, "cast concrete", CONCRETE, "cast_concrete")
part("parapet_in", "roof", "parapet inner face", BG, r"b_\.Rect\(At\(w, 0\.25f, Htop_", "Roof", "MAT_CONCRETE",
     "planar", "wall_len", None, "cast concrete", CONCRETE, "cast_concrete")
part("coping", "roof", "parapet coping (steel flashing)", BG, r"b_\.Box\(At\(w, ua, Htop_ \+ ph_", "Roof",
     "MAT_RUST_METAL", "planar", "wall_len", 25.0, "galvanised steel flashing", [], "galvanised")
# windows
part("reveal", "windows", "window reveal (jambs, head, bottom)", BG, r"void Reveal\(", "Reveal", "MAT_PANEL", "panel",
     1.45, 1.0, "precast concrete", CONCRETE, "cast_concrete")
part("sill_out", "windows", "outside sill (cast drip sill)", BG, r"void Sill\(", "Sill", "MAT_CONCRETE", "panel",
     1.6, 1.0, "cast concrete sill", CONCRETE, "cast_concrete")
part("frame", "windows", "window frame and mullion", BG, r"void WindowJoinery\(", "WindowJoinery", "MAT_FRAME",
     "panel", 1.45, 1.0, "painted softwood frame", WOOD, "painted_wood")
part("sash", "windows", "sash / fortochka (top-hung vent)", BG, r"const float ventH = 0\.42f", "WindowJoinery",
     "MAT_FRAME", "panel", 0.42, 1.0, "painted softwood sash", WOOD, "painted_wood")
part("glass", "windows", "glass panes (every window)", BG, r"void Pane\(", "Pane", "MAT_GLASS", "panel", 1.3, 1.0,
     "float glass", ["glass_imperfections"], "glass", "ShadeGlass: reflection plus interior mapping, dust and rain spots from the scan")
part("plywood_pane", "windows", "boarded pane (plywood)", BG, r"b_\.material = plywood \? MAT_PLYWOOD : MAT_GLASS",
     "Pane", "MAT_PLYWOOD", "panel", 1.3, 1.0, "weathered plywood", ["plywood"], "plywood")
part("sill_in", "windows", "inside sill (hero flat window board)", IP, r"float WindowBoard\(", "WindowBoard",
     "MAT_WOOD", "planar", 1.6, 2.0, "painted timber board", WOOD, "painted_wood",
     "other windows show an interior-mapped room (ShadeGlass), no modelled board")
part("pvc", "windows", "replacement PVC windows", FL, r"void PvcWindows\(", "PvcWindows", "MAT_PVC_FRAME", "planar",
     1.45, 1.0, "white PVC profile", ["weathered_pvc_tank"], "pvc")
# loggias
part("loggia_front", "loggias", "loggia parapet front (balcony front)", BG, r"void LoggiaCell\(", "LoggiaCell",
     "MAT_PANEL", "panel", "panel_w", 1.0, "precast concrete panel", CONCRETE, "cast_concrete")
part("loggia_top", "loggias", "loggia parapet top", BG, r"parapet top \(the loggia \"sill\"\)", "LoggiaCell",
     "MAT_PANEL", "panel", 2.72, 1.0, "precast concrete", CONCRETE, "cast_concrete")
part("loggia_in", "loggias", "loggia recess: parapet back, side fins, soffit, back wall", BG,
     r"// Interior of the recess\.", "LoggiaCell", "MAT_PANEL", "panel", 2.72, 1.5, "precast concrete", CONCRETE,
     "cast_concrete", "VF_LOGGIA, no VF_FACADE: no shader crop, only the panel's uv offset")
part("loggia_floor", "loggias", "loggia floor slab", BG, r"floor slab: walked concrete", "LoggiaCell", "MAT_TREAD", "panel", 2.72,
     1.5, "worn concrete floor slab", ["concrete_floor_worn_001"], "worn_concrete_floor")
part("balcony_door", "loggias", "balcony door frame, leaf panel and rail", BG, r"void DoorJoinery\(",
     "DoorJoinery", "MAT_FRAME", "panel", 2.1, 1.5, "painted softwood door", WOOD, "painted_wood")
part("loggia_glazing", "loggias", "residents' loggia glazing frames (wood or aluminium)", BG,
     r"void GlazedLoggia\(", "GlazedLoggia", "MAT_FRAME", "panel", 2.72, 1.0, "painted wood / aluminium frames", WOOD,
     "painted_wood", "45 % use MAT_RUST_METAL for aluminium sliders, also wrong (aluminium does not rust)")
part("glaze_life", "loggias", "pushed-out glazing: frames, sill board, visor", FL, r"void Glaze\(", "Glaze",
     "MAT_FRAME", "planar", 2.72, 1.0, "PVC, painted wood or aluminium frames", WOOD, "painted_wood",
     "visor and sill board use MAT_RUST_METAL (galvanised in reality)")
part("cladding", "loggias", "parapet cladding: profiled sheet or painted boards", FL, r"void Cladding\(", "Cladding",
     "MAT_RUST_METAL", "planar", 2.72, 1.0, "profiled steel sheet", ["rusty_corrugated_iron", "painted_metal_shutter"],
     "profiled_sheet", "flat boxes with a rust scan; the boards variant uses MAT_FRAME")
part("corrugated", "loggias", "corrugated sheet infill", FL, r"void Corrugated\(", "Corrugated", "MAT_RUST_METAL",
     "planar", 2.72, 1.0, "corrugated steel or plastic sheet", ["rusty_corrugated_iron"], "profiled_sheet")
part("rack", "loggias", "drying rack rods", BG, r"void LoggiaClutter\(", "LoggiaClutter", "MAT_RUST_METAL", "arc",
     2.72, 1.5, "rusted steel rod", RUST, "none", thin=True)
part("loggia_pipe", "loggias", "loggia down pipe", BG, r"b_\.Pole\(At\(w, op\.u1 - 0\.1f, v0", "LoggiaClutter",
     "MAT_RUST_METAL", "arc", 2.6, 1.5, "rusted steel pipe", RUST, "none",
     "the only drainpipe: these blocks drain the flat roof inside (Roof: roof drain)", thin=True)
part("crate", "loggias", "storage crate in open loggias", BG, r"b_\.material = MAT_FRAME;\s*\n\s*float a = op\.u0",
     "LoggiaClutter", "MAT_FRAME", "panel", 0.65, 1.5, "timber crate", WOOD, "boards")
# entrance and stair tower
part("tower_face", "entrance", "stair-tower face", BG, r"void StairTower\(", "StairTower", "MAT_CONCRETE", "panel",
     2.975, 1.0, "cast concrete", CONCRETE, "cast_concrete")
part("tower_side", "entrance", "stair-tower side faces (full height)", BG, r"// Tower sides and flashing cap\.",
     "StairTower", "MAT_CONCRETE", "planar", "tower_h", 1.0, "cast concrete", CONCRETE, "cast_concrete")
part("tower_cap", "roof", "stair-tower flashing cap", BG, r"b_\.Box\(At\(w, tu0 - 0\.03f, Ttop", "StairTower",
     "MAT_RUST_METAL", "planar", 3.0, 25.0, "galvanised steel flashing", [], "galvanised")
part("stair_frame", "entrance", "stairwell window frames", BG, r"// Stairwell joinery", "StairTower", "MAT_FRAME",
     "panel", 1.2, 2.0, "painted softwood frame", WOOD, "painted_wood")
part("stair_glass", "entrance", "stairwell glass", BG, r"Pane\(w, win\.u0 \+ ft, win\.v0 \+ ft, cu - 0\.03f",
     "StairTower", "MAT_GLASS", "panel", 0.6, 2.0, "float glass", [], "glass")
part("door", "entrance", "entrance door leaves (steel)", BG, r"// Entrance door \(two steel leaves\)", "StairTower",
     "MAT_RUST_METAL", "panel", 2.1, 1.0, "painted steel door", ["rusty_painted_metal"], "painted_steel")
part("door_handle", "entrance", "door handle", BG, r"// handle", "StairTower", "MAT_RUST_METAL", "panel", 0.2, 1.0,
     "painted or bare steel", RUST + ["rusty_painted_metal"], "none")
part("door_reveal", "entrance", "entrance door reveal", BG, r"Reveal\(w, door, -P, leafD\)", "StairTower",
     "MAT_CONCRETE", "panel", 2.1, 1.0, "cast concrete", CONCRETE, "cast_concrete")
part("steps", "entrance", "entrance steps (block-built entrances)", BR, r"b\.material = MAT_TREAD;",
     "BuildPorchSteps", "MAT_TREAD", "planar", 2.5, 1.0, "worn cast concrete treads", ["concrete_floor_worn_001"],
     "worn_concrete_floor")
part("canopy", "entrance", "entrance canopy slab (block-built entrances)", BG,
     r"b_\.Box\(At\(w, cu - canHalf, canUnder", "StairTower", "MAT_CONCRETE", "planar", 2.8, 1.0, "cast concrete",
     CONCRETE, "cast_concrete", "its top is bare concrete; real canopies carry roofing felt (the hero porch does)")
part("canopy_lamp", "entrance", "canopy lamp (emissive box)", BG, r"b_\.material = MAT_LAMP;", "StairTower",
     "MAT_LAMP", "planar", 0.16, 1.0, "frosted glass diffuser", [], "none", "emissive: little texture shows when lit")
part("porch_steps", "porch", "hero porch landing and steps", SB, r"// Landing and steps: the block generator's precast steps",
     "Porch", "MAT_TREAD", "planar", 2.6, 1.0, "worn cast concrete treads", ["concrete_floor_worn_001"],
     "worn_concrete_floor")
part("porch_canopy", "porch", "hero porch canopy slab", SB, r"// Canopy: cast slab against the tower", "Porch",
     "MAT_CONCRETE", "planar", 2.9, 1.0, "cast concrete", CONCRETE, "cast_concrete")
part("porch_felt", "porch", "hero porch canopy roofing felt", SB, r"b_\.material = MAT_ROOF;", "Porch", "MAT_ROOF",
     "planar", 2.9, 2.0, "bitumen roll roofing", ["tarred_gravel"], "bitumen_roof")
part("drip_edge", "porch", "canopy drip edge (painted steel)", SB, r"Paint\(v0, kPaintBlue", "Porch",
     "MAT_PAINTED_METAL", "planar", 2.9, 1.5, "painted steel sheet", ["rusty_painted_metal", "blue_metal_plate"],
     "painted_steel")
part("porch_posts", "porch", "canopy posts and footing caps", SB, r"Paint\(v0, kPaintGreen", "Porch",
     "MAT_PAINTED_METAL", "arc", 2.6, 1.0, "painted steel tube", ["rusty_painted_metal", "green_metal_rust"],
     "painted_steel")
part("wall_lamp", "porch", "porch wall lamp: bracket and glass box", SB, r"// Wall lamp on the tower face", "Porch",
     "MAT_PAINTED_METAL", "planar", 0.24, 1.5, "painted steel bracket", ["rusty_painted_metal", "green_metal_rust"],
     "painted_steel", "the glass box is MAT_LAMP (emissive)")
part("intercom", "porch", "intercom and its cable duct", SB, r"// Intercom on the tower face", "Porch",
     "MAT_PAINTED_METAL", "planar", 1.0, 1.0, "painted steel box, aluminium key pad", ["rusty_painted_metal"],
     "painted_steel")
part("pram_rails", "porch", "pram rails on the steps", SB, r"// Pram rails: two rusty steel channels", "Porch",
     "MAT_RUST_METAL", "planar", 1.4, 1.0, "rusted steel channel", RUST, "none")
part("icicles", "porch", "icicles on the drip edge", SB, r"// Icicles along the drip edge", "Porch", "MAT_SNOW", "arc",
     0.3, 1.5, "ice", [], "none", "claude-3 (snow) owns MAT_SNOW: ice is clear, a scan matters less than refraction",
     thin=True)
# roof
part("roof", "roof", "roof membrane", BG, r"b_\.material = MAT_ROOF;", "Roof", "MAT_ROOF", "planar", "roof_len", None,
     "bitumen roll roofing", ["tarred_gravel"], "bitumen_roof", "macro Fbm in scene.hlsl breaks the 3 m grid")
part("machine_room", "roof", "elevator machine room walls", BG, r"// Elevator machine room over the stair\.", "Roof",
     "MAT_CONCRETE", "planar", 3.2, None, "cast concrete", CONCRETE, "cast_concrete")
part("machine_lid", "roof", "machine room lid and door", BG, r"b_\.Box\(\{sc - 1\.68f, Htop_ \+ 2\.4f", "Roof",
     "MAT_RUST_METAL", "planar", 3.36, None, "galvanised steel / painted steel door", [], "galvanised")
part("roof_drain", "roof", "roof drain box and grate", BG, r"// Roof drain\.", "Roof", "MAT_RUST_METAL", "planar",
     0.36, None, "cast iron drain", RUST, "none", "the grate is MAT_SEALANT")
part("vent_stack", "roof", "vent stacks and caps", BG, r"// Vent stacks\.", "Roof", "MAT_CONCRETE", "planar", 1.3,
     None, "cast concrete, galvanised cap", CONCRETE, "cast_concrete")
part("antenna", "roof", "TV antennas (roof and facade)", BG, r"// Bent TV antennas\.", "Roof", "MAT_RUST_METAL",
     "arc", 4.0, None, "steel mast with aluminium elements", RUST, "none",
     "the aluminium elements would be dull grey, not rust; thin tubes, low priority", thin=True)
# facade life
part("dish", "life", "satellite dishes and arms", FL, r"void Dish\(", "Dish", "MAT_FRAME", "planar", 0.8, 3.0,
     "painted steel dish", [], "pvc", "the arm is MAT_RUST_METAL")
part("ac", "life", "air-conditioner units", FL, r"void AcUnit\(", "AcUnit", "MAT_FRAME", "planar", 0.8, 3.0,
     "powder-coated steel casing", [], "pvc", "grille and bracket are MAT_RUST_METAL")
part("flower_box", "life", "flower boxes (box, soil, stalks, brackets)", FL, r"void FlowerBox\(", "FlowerBox",
     "MAT_FRAME", "planar", 1.4, 1.0, "painted timber box", WOOD, "boards",
     "stalks are MAT_BARK (procedural); the soil is its own row")
part("flower_soil", "life", "flower box soil", FL, r"Mat\(MAT_DIRT, rr\.Uniform\(\), 0\);", "FlowerBox", "MAT_DIRT",
     "planar", 1.4, 1.0, "potting soil", ["dirt"], "soil", "MAT_DIRT is also the courtyard verge: one soil scan serves both")
part("laundry", "life", "laundry, ropes and rugs", FL, r"void HangLine\(", "HangLine", "MAT_CLOTH", "planar", 1.2,
     1.5, "cotton, linen, wool", [], "cloth", "life.hlsli is a placeholder: one flat colour per object")
part("cables", "life", "cables and feeds", FL, r"void Cables\(", "Cables", "MAT_RUST_METAL", "arc", 10.0, 3.0,
     "black PVC cable sheath", [], "none", "5-8 mm thick: material wrong (rust), texel density irrelevant",
     thin=True)


# ------------------------------------------------------------------------------------------------ code facts
def mat_ids(text: str) -> dict:
    return {m.group(1): int(m.group(2)) for m in re.finditer(r"#define\s+(MAT_[A-Z_]+)\s+(\d+)", text)
            if m.group(1) != "MAT_COUNT"}


def section_of(mat: str) -> str:
    return "material." + mat[len("MAT_"):].lower()


def png_width(path: Path) -> int | None:
    try:
        with open(path, "rb") as f:
            head = f.read(24)
    except OSError:
        return None
    if head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return None
    return struct.unpack(">I", head[16:20])[0]


def function_body(text: str, name: str) -> str:
    m = re.search(r"\b" + re.escape(name) + r"\s*\([^)]*\)\s*\{", text)
    if not m:
        return ""
    depth, i = 1, m.end()
    while i < len(text) and depth:
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[m.end():i - 1]


def shader_facts(root: Path) -> dict:
    """Per MAT_: which Shade*/Weather* functions run on it in scene.hlsl, whether they replace the scan's colour or
    roughness, whether they add procedural noise, and how its uv varies per object."""
    scene = (root / "shaders" / "scene.hlsl").read_text(encoding="utf-8")
    hlsli = "\n".join(p.read_text(encoding="utf-8") for p in sorted((root / "shaders").glob("*.hlsli")))
    facts: dict = {}
    # if (i.material == MAT_X) / (... MAT_X || ... MAT_Y) followed by Name(...) calls
    for m in re.finditer(r"if \(([^\n]*?MAT_[A-Z_]+[^\n]*)\)\s*\n?\s*(\{[^}]*\}|[A-Za-z]+\([^;]*;)", scene):
        cond, body = m.group(1), m.group(2)
        mats = re.findall(r"i\.material (?:==|>=|<=) (MAT_[A-Z_]+)", cond)
        if ">=" in cond and "<=" in cond and len(mats) == 2:
            mats = [f"{mats[0]}..{mats[1]}"]
        for fn in re.findall(r"\b((?:Shade|Weather)[A-Za-z]+)\(", body):
            for mt in mats:
                facts.setdefault(mt, {"fns": []})["fns"].append(fn)
    for mt, f in facts.items():
        f["replaces"], f["noise"] = [], False
        for fn in f["fns"]:
            src = function_body(hlsli, fn)
            for var, chan in (("albedo", "colour"), ("rough", "roughness")):
                for a in re.finditer(r"(?<![\w.])" + var + r"\s*=\s*([^;]+);", src):
                    rhs = a.group(1)
                    if var not in rhs and "texAlb" not in rhs and chan not in f["replaces"]:
                        f["replaces"].append(chan)
            if re.search(r"\b(Fbm|VNoise)\(", src):
                f["noise"] = True
    crop = re.search(r"MAT_(\w+)\)\s*\n\s*tuv \+= float2\(HashF\(i\.seed", scene)
    scanuv = re.findall(r"MAT_([A-Z_]+)[^\n]*\n[^\n]*Scan(?:Uv|Apply)\(", scene)
    return {"per_mat": facts, "crop": {"MAT_" + crop.group(1)} if crop else set(),
            "scanuv": {"MAT_" + s for s in scanuv}}


def mat_detail(facts: dict, mat: str) -> dict:
    out = {"fns": [], "replaces": [], "noise": False}
    for key, f in facts["per_mat"].items():
        if key == mat or (".." in key and _in_range(mat, key)):
            out["fns"] += f["fns"]
            out["replaces"] += [c for c in f["replaces"] if c not in out["replaces"]]
            out["noise"] = out["noise"] or f["noise"]
    return out


_IDS: dict = {}


def _in_range(mat: str, key: str) -> bool:
    a, b = key.split("..")
    return mat in _IDS and a in _IDS and b in _IDS and _IDS[a] <= _IDS[mat] <= _IDS[b]


# ------------------------------------------------------------------------------------------------ the main block
class Block:
    """The courtyard wall of [block.main] in world space, with the same formulas as block_gen.cpp."""

    def __init__(self, ini: sr.Ini, sec: str = "block.main"):
        g = lambda k, d: ini.num(sec, k, d)  # noqa: E731
        self.W, self.fh, self.plinth = g("panel_width", 3.0), g("floor_height", 2.8), g("plinth_height", 1.2)
        self.ph, self.Ld, self.D, self.sw = g("parapet_height", 0.9), g("loggia_depth", 1.2), g("depth", 12.0), \
            g("seam_width", 0.025)
        self.floors, self.sections = int(g("floors", 9)), int(g("sections", 4))
        self.bps, self.stair = int(g("bays_per_section", 6)), int(g("stair_bay", 2))
        self.pattern = [1 if v > 0.5 else 0 for v in ini.floats(sec, "loggia_pattern")] or [0]
        self.origin = tuple(ini.floats(sec, "origin") or [0.0, 0.0, 0.0])
        self.facing = math.radians(g("facing_degrees", 0.0))
        self.porches = [int(v) for v in ini.floats(sec, "street_porch")]
        self.L = self.sections * self.bps * self.W
        self.Htop = self.plinth + self.floors * self.fh

    def local(self, x, y, z):
        c, s = math.cos(self.facing), math.sin(self.facing)
        return (c * x + s * z + self.origin[0], y + self.origin[1], -s * x + c * z + self.origin[2])

    def court(self, u, v, d):  # At(court, u, v, d): along the courtyard facade, up, into the building
        return self.local(-self.L * 0.5 + u, v, d)

    def bay(self, sec: int, want: str) -> int:
        """Column of the first window / loggia bay after the stair bay of a section, or its stair bay."""
        if want == "stair":
            return sec * self.bps + self.stair
        for b in list(range(self.stair + 1, self.bps)) + list(range(0, self.stair)):
            if self.pattern[b % len(self.pattern)] == (1 if want == "loggia" else 0):
                return sec * self.bps + b
        raise ValueError(want)

    def extents(self) -> dict:
        run = (self.bps - 1) * self.W  # plinth between two tower gaps
        return {"panel_w": max(self.W, self.fh), "seam_len": self.Htop + self.ph - self.plinth, "plinth_run": run,
                "wall_len": self.L, "tower_h": self.Htop + self.ph, "roof_len": self.L - 0.5}


def cameras(b: Block) -> list[dict]:
    """Close-up cameras 1-2 m from each part group, with the world point of every part they measure."""
    sec = 1 if b.sections > 1 else 0
    cw, cl, ct = b.bay(sec, "window"), b.bay(sec, "loggia"), b.bay(sec, "stair")
    if sec in b.porches:
        raise SystemExit("texqa: section 1 has a street porch; pick another section")
    u0, v0 = cw * b.W, b.plinth
    ww = min(1.5, b.W * 0.6)
    o = (u0 + 0.5 * (b.W - ww), v0 + 0.85, u0 + 0.5 * (b.W + ww), v0 + 0.85 + 1.45)
    mid = 0.5 * (o[0] + o[2])
    ul = cl * b.W
    op = (ul + 0.14, v0 + 1.0, ul + b.W - 0.14, v0 + b.fh - 0.22)
    door = (op[0] + 0.2, v0, op[0] + 0.95, v0 + 2.1)
    win = (op[0] + 1.1, v0 + 0.85, op[2] - 0.2, v0 + 2.25)
    cu = ct * b.W + 0.5 * b.W
    wv0 = b.plinth + 0.5 * b.fh + 0.9
    hero_t = b.bay(b.porches[0], "stair") if b.porches else ct
    hu = hero_t * b.W + 0.5 * b.W
    sx0 = -b.L * 0.5 + sec * b.bps * b.W
    sc = sx0 + (b.stair + 0.5) * b.W
    H = b.Htop
    C, Lp = b.court, b.local
    cams = [
        dict(id="walls", group="walls", eye=C(u0 + b.W + 0.6, 1.3, -1.6), target=C(u0 + b.W - 0.8, 0.9, 0.0), fov=50,
             pts=[("panel", C(u0 + b.W - 0.35, 1.5, 0.0), 0.4), ("sealant", C(u0 + b.W, 1.5, 0.015), 0.035),
                  ("plinth", C(u0 + b.W - 0.5, 0.75, -0.04), 0.5), ("plinth_vent", C(u0 + 1.5, 0.42, 0.14), 0.2),
                  ("vent_reveal", C(u0 + 1.5, 0.3, 0.07), 0.1)]),
        dict(id="window", group="windows", eye=C(o[2] + 0.5, o[1] + 0.45, -1.4), target=C(mid - 0.1, o[1] + 0.6, 0.1),
             fov=45,
             pts=[("frame", C(o[0] + 0.0325, o[1] + 0.7, 0.12), 0.06), ("frame", C(mid, o[1] + 0.5, 0.114), 0.07),
                  ("glass", C(mid + 0.35, o[1] + 0.4, 0.155), 0.4), ("reveal", C(o[0], o[1] + 0.7, 0.07), 0.12),
                  ("sill_out", C(mid + 0.3, o[1] - 0.03, -0.07), 0.05), ("panel", C(o[2] + 0.3, o[1] + 0.3, 0.0), 0.3)]),
        dict(id="loggia", group="loggias", eye=C(ul + 0.5 * b.W + 0.6, v0 + 1.6, -1.3),
             target=C(ul + 0.5 * b.W, v0 + 1.5, 0.8), fov=55,
             pts=[("loggia_front", C(ul + 1.5, v0 + 0.85, 0.0), 0.2), ("loggia_top", C(ul + 1.0, v0 + 1.0, 0.04), 0.06),
                  ("loggia_in", C(op[0], v0 + 2.0, 0.6), 0.3), ("loggia_in", C(op[0] + 1.02, v0 + 2.4, b.Ld), 0.1),
                  ("loggia_in", C(ul + 1.5, op[3], 0.6), 0.4), ("balcony_door", C(door[0] + 0.03, v0 + 1.7, b.Ld + 0.04), 0.05),
                  ("frame", C(win[0] + 0.0325, v0 + 1.5, b.Ld + 0.04), 0.06)]),
        dict(id="door", group="entrance", eye=C(cu + 0.7, 1.5, -1.9), target=C(cu - 0.2, 1.3, 0.0), fov=50,
             pts=[("door", C(cu - 0.35, 1.3, 0.06), 0.4), ("door_handle", C(cu - 0.105, 1.1, 0.035), 0.02),
                  ("door_reveal", C(cu - 0.65, 1.6, -0.1), 0.15), ("tower_face", C(cu - 1.1, 1.6, -0.3), 0.3),
                  ("steps", C(cu, 0.45, -0.6), 0.4)]),
        dict(id="canopy", group="entrance", eye=C(cu + 0.9, 1.6, -2.6), target=C(cu, 2.4, -1.0), fov=55,
             pts=[("canopy", C(cu - 0.5, 2.62, -1.2), 0.5), ("canopy", C(cu + 0.3, 2.7, -1.8), 0.1),
                  ("canopy_lamp", C(cu, 2.56, -0.38), 0.06)]),
        dict(id="steps", group="entrance", eye=C(cu + 1.6, 1.2, -2.8), target=C(cu, 0.2, -1.4), fov=55,
             pts=[("steps", C(cu - 0.6, 0.45, -0.7), 0.4), ("steps", C(cu, 0.30, -1.25), 0.2),
                  ("steps", C(cu + 0.3, 0.075, -2.0), 0.1)]),
        dict(id="tower", group="entrance", eye=C(cu + 0.6, wv0 + 0.4, -1.9), target=C(cu - 0.1, wv0 + 0.5, -0.2), fov=45,
             pts=[("stair_frame", C(cu - 0.57, wv0 + 0.6, -0.2), 0.05), ("stair_glass", C(cu - 0.3, wv0 + 0.35, -0.165), 0.3),
                  ("tower_face", C(cu - 0.9, wv0 + 0.6, -0.3), 0.4), ("sill_out", C(cu + 0.3, wv0 - 0.03, -0.37), 0.05)]),
        dict(id="porch", group="porch", eye=C(hu + 1.4, 1.7, -2.3), target=C(hu + 0.2, 1.3, -0.3), fov=55,
             pts=[("intercom", C(hu + 0.93, 1.45, -0.345), 0.1), ("door", C(hu - 0.35, 1.3, 0.06), 0.4),
                  ("wall_lamp", C(hu - 0.98, 2.3, -0.45), 0.1), ("porch_steps", C(hu + 0.3, 0.45, -1.0), 0.4)]),
        dict(id="porch_canopy", group="porch", eye=C(hu - 0.6, 1.8, -3.3), target=C(hu, 2.6, -1.5), fov=55,
             pts=[("porch_canopy", C(hu + 0.4, 2.65, -1.2), 0.5), ("drip_edge", C(hu - 0.3, 2.66, -2.07), 0.05),
                  ("porch_posts", C(hu - 1.38, 1.9, -1.765), 0.05)]),
        dict(id="porch_top", group="porch", eye=C(hu + 1.0, 3.9, -3.2), target=C(hu, 2.78, -1.2), fov=50,
             pts=[("porch_felt", C(hu + 0.2, 2.782, -1.0), 0.5), ("drip_edge", C(hu + 0.5, 2.8, -2.06), 0.02)]),
        dict(id="roof", group="roof", eye=Lp(sc + 3.2, H + 1.7, 0.7), target=Lp(sc + 1.2, H + 0.4, 2.4), fov=60,
             pts=[("roof", Lp(sc + 2.4, H, 2.6), 0.5), ("machine_room", Lp(sc + 1.6, H + 1.2, 2.5), 0.5),
                  ("machine_lid", Lp(sc + 1.68, H + 2.43, 2.5), 0.03)]),
        dict(id="parapet", group="roof", eye=Lp(sc + 4.5, H + 1.6, 2.2), target=Lp(sc + 4.5, H + 0.6, 0.25), fov=55,
             pts=[("parapet_in", Lp(sc + 4.5, H + 0.5, 0.25), 0.4), ("coping", Lp(sc + 4.3, H + b.ph + 0.035, 0.12), 0.15),
                  ("roof", Lp(sc + 4.9, H, 1.0), 0.5)]),
        dict(id="facade_life", group="life", eye=C(u0 - 3.0, 1.7, -7.5), target=C(u0 + 1.5, 9.0, 0.0), fov=55, pts=[]),
        dict(id="asphalt", group="reference", eye=None, target=None, fov=50, pts=[("asphalt_ref", None, 0.5)]),
    ]
    # The standard itself: courtyard asphalt 1.6 m below the eye, 1.2 m out (the walk's view of the ground).
    gx, gz = -0.5 * b.L + (cw + 0.5) * b.W, -9.0
    cams[-1].update(eye=(gx + 0.4, 1.6, gz + 1.2), target=(gx, 0.0, gz), pts=[("asphalt_ref", (gx, 0.0, gz), 0.5)])
    return cams


# ------------------------------------------------------------------------------------------------ inventory
def resolve(root: Path, assets: Path) -> tuple[list[dict], list[str]]:
    errors = []
    ini = sr.Ini(root / "data" / "scene.cfg")
    ids = mat_ids((root / "src" / "shared" / "shader_shared.h").read_text(encoding="utf-8"))
    _IDS.clear()
    _IDS.update(ids)
    sets = []
    for i in range(32):
        v = ini.get("textures", f"set{i}")
        if v is None:
            break
        sets.append(v)
    facts = shader_facts(root)
    blk = Block(ini)
    ext = blk.extents()
    texts: dict = {}
    rows = []
    for p in P:
        r = dict(p)
        text = texts.setdefault(p["file"], (root / p["file"]).read_text(encoding="utf-8"))
        m = re.search(p["anchor"], text)
        if not m:
            errors.append(f"{p['id']}: anchor /{p['anchor']}/ not found in {p['file']}")
            r["line"] = None
        else:
            r["line"] = text.count("\n", 0, m.start()) + 1
        if p["mat"] not in ids:
            errors.append(f"{p['id']}: {p['mat']} is not in shader_shared.h")
        sec = section_of(p["mat"])
        r["section"] = sec
        tex = ini.get(sec, "tex")
        if tex is None:
            errors.append(f"{p['id']}: [{sec}] not in data/scene.cfg")
            tex = "-1"
        r["tex"], r["tile"] = int(float(tex)), ini.num(sec, "tile", 1.0)
        r["extent_m"] = ext[p["extent"]] if isinstance(p["extent"], str) else float(p["extent"])
        if 0 <= r["tex"] < len(sets):
            name = Path(sets[r["tex"]]).name
            r["set"] = name
            px = png_width(assets / Path(sets[r["tex"]]).relative_to("assets") .with_name(name + "_diff_2k.png"))
            r["px"], r["px_assumed"] = (px, False) if px else (2048, True)
            r["mm_texel"] = r["tile"] * 1000.0 / r["px"]
            r["scan_mm"] = SCAN_MM.get(name)
            r["scale"] = r["tile"] * 1000.0 / r["scan_mm"] if r["scan_mm"] else None
        else:
            r.update(set=None, px=None, px_assumed=False, mm_texel=None, scan_mm=None, scale=None)
        if p["id"] in SHADER_SCANS:
            name, tile, file, proof = SHADER_SCANS[p["id"]]
            if not re.search(proof, (root / file).read_text(encoding="utf-8")):
                errors.append(f"{p['id']}: /{proof}/ not found in {file}, so its scan is no longer known")
            ids_on_disk = [Path(v).name for v in sets]
            mm = SCAN_MM.get(name)
            r.update(set=name, tex=ids_on_disk.index(name) if name in ids_on_disk else -1, px=2048, px_assumed=True,
                     tile=tile or r["tile"], mm_texel=tile * 1000.0 / 2048 if tile else 0.0, scan_mm=mm,
                     scale=tile * 1000.0 / mm if tile and mm else None)
        d = mat_detail(facts, p["mat"])
        r["shader_fns"], r["replaces"], r["noise"] = d["fns"], d["replaces"], d["noise"]
        if p["mat"] in facts["scanuv"]:
            r["uv_kind"] = "ScanUv: own crop and orientation per object"
        elif p["mat"] in facts["crop"] and p["uv"] == "panel" and p["id"] in ("panel", "panel_edge", "loggia_front",
                                                                           "loggia_top", "reveal"):
            r["uv_kind"] = "own crop per panel (scene.hlsl seed offset + uOff), fixed orientation"
        elif p["uv"] == "panel":
            r["uv_kind"] = "own crop per panel (uOff/vOff), fixed orientation"
        elif p["uv"] == "arc":
            r["uv_kind"] = "metres around/along the tube, fixed orientation"
        else:
            r["uv_kind"] = "planar metres: crop shifts with position, fixed orientation"
        # a sliver under 5 % of the scan does not read as a repeat; nor does a repeat along a rod or a cable
        r["repeats_inside"] = r["set"] is not None and not p["thin"] and r["extent_m"] > r["tile"] * 1.05
        if r["nearest"]:
            r["px_mm_900"] = 2 * r["nearest"] * math.tan(math.radians(25)) / 900 * 1000
            r["px_mm_2160"] = 2 * r["nearest"] * math.tan(math.radians(25)) / 2160 * 1000
        else:
            r["px_mm_900"] = r["px_mm_2160"] = None
        verdict(r)
        rows.append(r)
    return rows, errors


def verdict(r: dict) -> None:
    why = []
    if r["set"] is None:
        r["verdict"], r["why"] = "no scan", ["tex = -1: flat tint" + (" + procedural noise" if r["noise"] else "")]
        return
    if r["set"] not in r["accepts"]:
        why.append(f"`{r['set']}` is {SCAN_IS.get(r['set'], 'another material')}, not {r['real']}")
    for chan in r["replaces"] if not set(r["shader_fns"]) & SCAN_FNS else []:
        why.append(f"{chan} procedural ({', '.join(f for f in r['shader_fns'])})")
    if r["mm_texel"] > STANDARD_MM + 1e-6:
        why.append(f"{r['mm_texel']:.2f} mm per texel, coarser than {STANDARD_MM}")
    if r["scale"] and abs(r["scale"] - 1.0) > SCALE_TOLERANCE:
        why.append(f"scan drawn at {r['scale']:.2f}x its real size")
    if r["repeats_inside"]:
        why.append(f"repeats inside one object ({r['extent_m']:.2f} m surface, {r['tile']:.2f} m scan)")
    r["verdict"], r["why"] = ("meets" if not why else "below"), why


# ------------------------------------------------------------------------------------------------ renders
def render_all(exe: Path, cams: list[dict], gate_root: Path, force: bool = False) -> None:
    with gpu_lock.hold(gpu_lock.marker_path(gate_root), "qa texqa renders", max_wait_min=45.0):
        for c in cams:
            cam = sr.Camera(c["eye"], c["target"], c["fov"])
            for view in ("final", "albedo"):
                out = SHEET_DIR / "captures" / f"{c['id']}_{view}.png"
                if out.exists() and not force:
                    continue  # delete a capture to render it again
                args = ["--camera", cam.arg()] + (["--debug-view", "albedo"] if view == "albedo" else [])
                sr.render(exe, out, args, RENDER_W, RENDER_H, warmup=5, timeout=240)
                print(f"texqa: rendered {out.name}", flush=True)


def lum(row, i):
    return 0.2126 * row[i] + 0.7152 * row[i + 1] + 0.0722 * row[i + 2]


def detail(img, cx: float, cy: float, r: int) -> dict | None:
    """Mean |L - 3x3 mean| over a (2r+1)^2 patch, relative to the patch's mean L: fine detail the eye reads as
    texture. A flat tint gives about 0; the asphalt reference sets the scale."""
    w, h, ch, rows = img
    x0, y0, x1, y1 = int(cx) - r, int(cy) - r, int(cx) + r, int(cy) + r
    if x0 < 1 or y0 < 1 or x1 >= w - 1 or y1 >= h - 1:
        return None
    L = {(x, y): lum(rows[y], x * ch) for y in range(y0 - 1, y1 + 2) for x in range(x0 - 1, x1 + 2)}
    hp = mean = 0.0
    n = 0
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            box = sum(L[(x + i, y + j)] for i in (-1, 0, 1) for j in (-1, 0, 1)) / 9.0
            hp += abs(L[(x, y)] - box)
            mean += L[(x, y)]
            n += 1
    mean /= n
    return {"detail": hp / n / max(mean, 1.0), "mean": mean}


def measure(cams: list[dict]) -> dict:
    """Per part id: the detail of its patches in the final and albedo captures (the median over its points)."""
    found: dict = {}
    for c in cams:
        imgs = {}
        for view in ("final", "albedo"):
            f = SHEET_DIR / "captures" / f"{c['id']}_{view}.png"
            if f.exists():
                imgs[view] = sr.read_png(f)
        if len(imgs) < 2:
            continue
        cam = sr.Camera(c["eye"], c["target"], c["fov"])
        c["marks"] = []
        for pid, pt, size in c["pts"]:
            x, y, depth = cam.project(pt, RENDER_W, RENDER_H)
            pix = 2 * depth * math.tan(math.radians(c["fov"]) / 2) / RENDER_H
            r = int(max(2, min(24, 0.35 * size / max(pix, 1e-6))))
            fa, al = detail(imgs["final"], x, y, r), detail(imgs["albedo"], x, y, r)
            c["marks"].append((pid, x, y, r))
            if fa and al:
                found.setdefault(pid, []).append({"cam": c["id"], "x": round(x), "y": round(y), "r": r,
                                                  "final": round(fa["detail"], 4), "albedo": round(al["detail"], 4),
                                                  "albedo_mean": round(al["mean"], 1), "depth_m": round(depth, 2)})
    return found


# 3x5 digits for the sheet markers
DIGITS = ["111101101101111", "010110010010111", "111001111100111", "111001111001111", "101101111001001",
          "111100111001111", "111100111101111", "111001001001001", "111101111101111", "111101111001111"]


def draw_marks(rows, w, h, marks, numbers, scale):
    def put(x, y, col):
        if 0 <= x < w and 0 <= y < h:
            rows[y][3 * x:3 * x + 3] = bytes(col)
    for pid, x, y, r in marks:
        x, y, r = int(x / scale), int(y / scale), max(2, int(r / scale))
        for t in range(-r, r + 1):
            for col, (a, b) in (((255, 230, 0), (x + t, y - r)), ((255, 230, 0), (x + t, y + r)),
                                ((255, 230, 0), (x - r, y + t)), ((255, 230, 0), (x + r, y + t))):
                put(a, b, col)
        label = str(numbers.get(pid, 0))
        for k, ch in enumerate(label):
            g = DIGITS[int(ch)]
            for gy in range(5):
                for gx in range(3):
                    if g[gy * 3 + gx] == "1":
                        for sy in range(2):
                            for sx in range(2):
                                put(x + r + 2 + k * 8 + gx * 2 + sx, y - r + gy * 2 + sy, (255, 230, 0))


def half(img):
    w, h, ch, rows = img
    out = []
    for y in range(0, h - 1, 2):
        a, b = rows[y], rows[y + 1]
        line = bytearray()
        for x in range(0, w - 1, 2):
            i, j = x * ch, (x + 1) * ch
            for k in range(3):
                line.append((a[i + k] + a[j + k] + b[i + k] + b[j + k] + 2) // 4)
        out.append(line)
    return w // 2, h // 2, out


def contact_sheets(cams: list[dict], numbers: dict) -> list[str]:
    written = []
    groups: dict = {}
    for c in cams:
        groups.setdefault(c["group"], []).append(c)
    for g, cs in groups.items():
        tiles = []
        for c in cs:
            pair = []
            for view in ("final", "albedo"):
                f = SHEET_DIR / "captures" / f"{c['id']}_{view}.png"
                if not f.exists():
                    break
                w, h, rows = half(sr.read_png(f))
                draw_marks(rows, w, h, c.get("marks", []), numbers, 2)
                pair.append((w, h, rows))
            if len(pair) == 2:
                tiles.append(pair)
        if not tiles:
            continue
        w, h = tiles[0][0][0], tiles[0][0][1]
        sheet = []
        for pair in tiles:
            for y in range(h):
                sheet.append(bytes(pair[0][2][y]) + b"\x10\x10\x10" * 4 + bytes(pair[1][2][y]))
            sheet += [b"\x10" * (3 * (2 * w + 4))] * 4
        out = SHEET_DIR / f"{g}.png"
        sr.write_png(out, 2 * w + 4, len(sheet), sheet)
        written.append(out.relative_to(OUT_DIR.parent.parent).as_posix())
    return written


# ------------------------------------------------------------------------------------------------ report
def fmt(v, spec):
    return "-" if v is None else format(v, spec)


def write_report(rows: list[dict], meas: dict, sheets: list[str], root: Path, assets: Path, cams: list[dict]) -> str:
    now = datetime.datetime.now()
    try:
        head = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=root, capture_output=True, text=True,
                              timeout=20).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        head = "unknown"
    ref = meas.get("asphalt_ref", [{}])
    ref_al = sorted(m["albedo"] for m in ref)[len(ref) // 2] if ref and ref[0] else None
    ref_fi = sorted(m["final"] for m in ref)[len(ref) // 2] if ref and ref[0] else None
    numbers = {r["id"]: i + 1 for i, r in enumerate(rows)}
    walk = [r for r in rows if r["nearest"]]
    count = lambda rs, v: sum(1 for r in rs if r["verdict"] == v)  # noqa: E731
    L = []
    a = L.append
    a("# Building texture inventory: which parts meet the asphalt standard")
    a("")
    a(f"Generated by `python -I tools/review/texqa.py` on {now:%Y-%m-%d} at {now:%I:%M %p} CT from `{head}` "
      f"(qa track, claude-2). Scans read from `{assets.as_posix()}`. Regenerate after any material, scan or builder "
      "change; the tool exits 1 when a builder anchor or material no longer resolves.")
    a("")
    a("**The standard** (HANDOFF.md, Milestone 2 part 1): the courtyard asphalt is a Poly Haven photo scan (colour, "
      "normal, roughness), 3.0 m drawn at 3.0 m on 2048 px = 1.46 mm per texel. A part **meets** it when its material "
      "samples a scan of its real material, no shader replaces the scan's colour or roughness, a texel is 1.5 mm or "
      "finer, the scan is drawn within 25 % of its captured size, and one object is no larger than one repeat of the scan.")
    a("")
    a(f"**Result: {count(rows, 'meets')} meet, {count(rows, 'below')} below, {count(rows, 'no scan')} no scan** "
      f"({len(rows)} parts). Of the {len(walk)} parts seen from the walk: {count(walk, 'meets')} meet, "
      f"{count(walk, 'below')} below, {count(walk, 'no scan')} no scan.")
    a("")
    a("## Scan sets on disk at their captured size")
    a("")
    a("| set | id | scan (Poly Haven) | captured | px | mm/texel at captured size | meets 1.5 mm |")
    a("|---|---|---|---|---|---|---|")
    ini = sr.Ini(root / "data" / "scene.cfg")
    for i in range(32):
        v = ini.get("textures", f"set{i}")
        if v is None:
            break
        n = Path(v).name
        px = png_width(assets / Path(v).relative_to("assets").with_name(n + "_diff_2k.png"))
        pxs = px or 2048
        mm = SCAN_MM.get(n)
        a(f"| set{i} | `{n}` | {SCAN_IS.get(n, '?')} | {fmt(mm and mm / 1000, '.2f')} m | {pxs}{'' if px else ' (assumed)'} "
          f"| {fmt(mm and mm / pxs, '.2f')} | {'yes' if mm and mm / pxs <= STANDARD_MM else '**no**'} |")
    a("")
    a("`preconcrete_wall_001` (4 m) and `concrete_panels` (8 m) are the only scans as large as a 3.0 x 2.8 m panel, "
      "and at 2k neither reaches 1.5 mm per texel (1.95 and 3.91). A panel scan that covers a whole panel needs the 4k "
      "file of `preconcrete_wall_001` (0.98 mm) or a blend of a large scan for the shape and a small one for the grain.")
    a("")
    a("## Inventory")
    a("")
    a("`#` is the number on the contact sheets. mm/texel: tile metres / scan pixels (x = drawn size / captured size). "
      "Near: closest the walk gets (m) and one 1600x900 / 3840x2160 pixel there (mm, 50 degree view). Render: local "
      "contrast in the albedo and the final capture at the part's patch (mean |L - 3x3 mean| / mean L, median over its "
      f"patches; asphalt reference, marked 0 on the sheets: {fmt(ref_al, '.3f')} / {fmt(ref_fi, '.3f')}). It depends on "
      "the material (aggregate is far more contrasty than cast concrete), so compare like with like; a flat tint with "
      "procedural chips can score as high as a smooth scan. `-` = not measured.")
    a("")
    a("| # | group | part | builder | MAT / section | scan | mm/texel | uv per object | near (px mm) | render alb / fin | verdict |")
    a("|---|---|---|---|---|---|---|---|---|---|---|")
    for r in rows:
        ms = meas.get(r["id"], [])
        rend = "-"
        if ms:
            al = sorted(m["albedo"] for m in ms)[len(ms) // 2]
            fi = sorted(m["final"] for m in ms)[len(ms) // 2]
            rend = f"{al:.3f} / {fi:.3f}"
        scan = f"`{r['set']}` (set{r['tex']})" if r["set"] else "none"
        mm = f"{r['mm_texel']:.2f} (x{fmt(r['scale'], '.2f')})" if r["set"] else "-"
        near = f"{r['nearest']:g} ({r['px_mm_900']:.2f} / {r['px_mm_2160']:.2f})" if r["nearest"] else "not seen"
        v = {"meets": "meets", "below": "**below**", "no scan": "**no scan**"}[r["verdict"]]
        why = (": " + "; ".join(r["why"])) if r["why"] else ""
        a(f"| {numbers[r['id']]} | {r['group']} | {r['part']} | `{r['builder']}` {r['file'].split('/')[-1]}:{r['line']} | "
          f"`{r['mat']}` [{r['section']}] | {scan} | {mm} | {r['uv_kind']} | {near} | {rend} | {v}{why}"
          + (f" ({r['note']})" if r["note"] else "") + " |")
    a("")
    a("Shader overrides found in the code (scene.hlsl calls, functions read from shaders/*.hlsli):")
    seen = set()
    for r in rows:
        key = r["mat"]
        if r["shader_fns"] and key not in seen:
            seen.add(key)
            extra = []
            if r["replaces"]:
                extra.append("replaces " + " and ".join(r["replaces"]))
            if r["noise"]:
                extra.append("adds Fbm/VNoise patterns")
            a(f"- `{key}`: {', '.join(dict.fromkeys(r['shader_fns']))}" + (f" ({'; '.join(extra)})" if extra else ""))
    a("")
    a("## What each failing part needs")
    a("")
    a("| need | real material | parts (#) | best CC0 candidates (checked 2026-12-19, not downloaded) |")
    a("|---|---|---|---|")
    by_need: dict = {}
    for r in rows:
        if r["verdict"] != "meets":
            by_need.setdefault(r["need"], []).append(r)
    for need, rs in by_need.items():
        real, cands = NEEDS[need]
        cs = []
        for c in cands:
            if c.startswith("disk:"):
                cs.append(f"`{c[5:]}` (on disk, no download)")
            else:
                src, mm, mb, what = CANDIDATES[c]
                dens = f", {mm / 2048:.2f} mm/texel at 2k" if mm else ""
                cs.append(f"[{c}]({cand_url(c)}) ({src}, {what}{dens}, {mb} MB)")
        if need == "cast_concrete":
            cs = ["no download: the scans on disk are the right material; the fix is uv (ScanUv per object, a scan "
                  "at least as large as the object) and the facade work in progress (codex, shading)"]
        if need == "none":
            real, cs = "(material right or texture irrelevant)", ["see the notes column"]
        if need == "mastic" and not cs:
            cs = ["none suitable found: " + REJECTED["bitumen"]]
        a(f"| {need} | {real} | {', '.join(str(numbers[r['id']]) for r in rs)} | {'<br>'.join(cs)} |")
    a("")
    a("Rejected: " + "; ".join(f"`{k}`: {v}" for k, v in REJECTED.items()) + ".")
    a("")
    a("## Downloads to ask the owner for")
    a("")
    a("First choice: the best candidate of a need whose best option is not already on disk. Alternatives only if the "
      "first choice fails its look gate.")
    a("")
    a("| scan | source | page | captured | mm/texel at 2k | 2k PNG maps | role |")
    a("|---|---|---|---|---|---|---|")
    first = {}
    for need in by_need:
        cands = NEEDS[need][1]
        if cands and not cands[0].startswith("disk:"):
            first.setdefault(cands[0], []).append(need)
    total = total_alt = 0.0
    for c, (src, mm, mb, what) in sorted(CANDIDATES.items(), key=lambda kv: kv[0] not in first):
        alt = [need for need, (_, cands) in NEEDS.items() if c in cands and need in by_need and need not in first.get(c, [])]
        if c not in first and not alt:
            continue
        role = []
        if c in first:
            role.append("**first choice** for " + ", ".join(first[c]))
            total += mb
        else:
            total_alt += mb
        if alt:
            role.append("alternative for " + ", ".join(alt))
        a(f"| `{c}` | {src} | {cand_url(c)} | {fmt(mm and mm / 1000, '.2f')} m | {fmt(mm and mm / 2048, '.2f')} | "
          f"{mb} MB | {'; '.join(role)} |")
    a(f"| **first choices** | | | | | **{total:.1f} MB** | {len(first)} sets |")
    a(f"| alternatives | | | | | {total_alt:.1f} MB | |")
    a("")
    a("## Contact sheets")
    a("")
    a("Each sheet: per camera, the final render (left) and `--debug-view albedo` (right) at half size, the measured "
      "patch of every part boxed and numbered as in the table. Captures in `review/qa/inventory/captures/`.")
    a("")
    for s in sheets:
        a(f"- `{s}`")
    if not sheets:
        a("- not rendered yet (`--render EXE`)")
    a("")
    a("| camera | eye | target | fov | parts |")
    a("|---|---|---|---|---|")
    for c in cams:
        ids = ", ".join(dict.fromkeys(f"{numbers.get(p[0], p[0])}" for p in c["pts"]))
        a(f"| {c['id']} | {', '.join(f'{v:.2f}' for v in c['eye'])} | {', '.join(f'{v:.2f}' for v in c['target'])} | "
          f"{c['fov']} | {ids} |")
    a("")
    a("## Not built, or out of this inventory")
    a("")
    a("- External drainpipes and gutters: none; the flat roof drains inside (Roof: roof drain), as on these series. The "
      "only pipe is the loggia down pipe.")
    a("- Open balconies with steel rails, house-number plates and entrance signs: not built.")
    a("- Ground, street furniture, garages, kiosk, trees, cars and snow banks: not building parts (street, scenery, "
      "shading tracks).")
    a("- Interiors: only the hero flat is modelled; its board is row `sill_in`. Every other window shows a room drawn "
      "by `ShadeGlass` (interior mapping).")
    return "\n".join(L) + "\n"


# ------------------------------------------------------------------------------------------------ checks
def selftest(root: Path) -> int:
    fails = []
    ok = lambda c, m: None if c else fails.append(m)  # noqa: E731
    ok(abs(3000 / 2048 - 1.4648) < 1e-3, "asphalt density")
    r = dict(set="rusty_metal_02", accepts=[], real="painted wood", replaces=["roughness"], shader_fns=["ShadeFrame"],
             mm_texel=1000 / 2048, scale=1.0, repeats_inside=True, extent_m=1.45, tile=1.0, noise=True)
    verdict(r)
    ok(r["verdict"] == "below" and len(r["why"]) == 3, f"verdict reasons {r['why']}")
    r2 = dict(r, set="asphalt_02", accepts=["asphalt_02"], replaces=[], mm_texel=3000 / 2048, repeats_inside=False)
    verdict(r2)
    ok(r2["verdict"] == "meets", f"asphalt verdict {r2['why']}")
    r3 = dict(r2, set=None)
    verdict(r3)
    ok(r3["verdict"] == "no scan", "no scan")
    ok(function_body("void F(int a) { if (x) { y = 1; } z = 2; } void G() {}", "F") == " if (x) { y = 1; } z = 2; ",
       "function_body")
    hl = "void ShadeX(PixelIn p, inout float3 albedo, inout float rough)\n{\n    rough = lerp(0.5, 0.9, n);\n" \
         "    albedo = lerp(albedo, 0.1, Fbm(p.uv, 2));\n}\n"
    sh = "        if (i.material == MAT_FRAME)\n            ShadeX(pin, texAlb, albedo, rough, metal);\n"
    tmp = root / "review" / "qa" / "texqa_selftest"
    (tmp / "shaders").mkdir(parents=True, exist_ok=True)
    (tmp / "shaders" / "scene.hlsl").write_text(sh, encoding="utf-8")
    (tmp / "shaders" / "x.hlsli").write_text(hl, encoding="utf-8")
    f = shader_facts(tmp)
    ok(f["per_mat"].get("MAT_FRAME", {}).get("replaces") == ["roughness"], f"replaces {f['per_mat']}")
    ok(f["per_mat"].get("MAT_FRAME", {}).get("noise") is True, "noise")
    img = (40, 40, 3, [bytearray([100] * 120) for _ in range(40)])
    ok(detail(img, 20, 20, 5)["detail"] == 0.0, "flat detail")
    img2 = (40, 40, 3, [bytearray(([0] * 3 + [200] * 3) * 20) for _ in range(40)])
    ok(detail(img2, 20, 20, 5)["detail"] > 0.5, "stripes detail")
    cam = sr.Camera((0, 0, -2), (0, 0, 0), 50)
    x, y, d = cam.project((0, 0, 0), 1600, 900)
    ok(abs(x - 800) < 1e-6 and abs(y - 450) < 1e-6 and abs(d - 2) < 1e-9, "projection")
    for p in P:
        ok(p["need"] in NEEDS, f"{p['id']}: need {p['need']}")
    for need, (_, cands) in NEEDS.items():
        for c in cands:
            ok(c.startswith("disk:") or c in CANDIDATES, f"{need}: {c}")
    print("texqa selftest: " + ("pass" if not fails else "FAIL " + "; ".join(fails)))
    return 1 if fails else 0


def check_candidates() -> int:
    import urllib.request
    bad = 0
    for c, (src, mm, mb, _) in CANDIDATES.items():
        url = (f"https://api.polyhaven.com/info/{c}" if src == "polyhaven" else
               f"https://ambientcg.com/api/v2/full_json?id={c}&include=downloadData")
        try:
            with urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "texqa"}), timeout=30) as f:
                d = json.load(f)
            okk = ("name" in d) if src == "polyhaven" else d.get("numberOfResults", 0) >= 1
        except (OSError, ValueError):
            okk = False
        bad += not okk
        print(f"{'ok  ' if okk else 'GONE'} {c} ({src})")
    return 1 if bad else 0


def main() -> int:
    global OUT_DIR, SHEET_DIR
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--assets", type=Path, default=ROOT / "assets", help="folder holding third_party/polyhaven/...")
    ap.add_argument("--render", type=Path, help="stalwart.exe to render the close-ups with")
    ap.add_argument("--gate-root", type=Path, help="checkout whose handoff/live/GPU_BUSY gates the GPU (default: the "
                                                   "exe's checkout)")
    ap.add_argument("--out", type=Path, default=OUT_DIR, help="review folder for the inventory and sheets "
                                                                "(default review/qa of this checkout)")
    ap.add_argument("--reanalyse", action="store_true", help="measure the captures already on disk")
    ap.add_argument("--force", action="store_true", help="render every capture again")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--check-candidates", action="store_true")
    a = ap.parse_args()
    if a.selftest:
        return selftest(ROOT)
    if a.check_candidates:
        return check_candidates()
    OUT_DIR, SHEET_DIR = a.out.resolve(), a.out.resolve() / "inventory"
    t0 = time.perf_counter()
    rows, errors = resolve(ROOT, a.assets)
    cams = cameras(Block(sr.Ini(ROOT / "data" / "scene.cfg")))
    if a.render:
        exe = a.render.resolve()
        gate = a.gate_root.resolve() if a.gate_root else next(
            (p for p in exe.parents if (p / "handoff" / "live").is_dir()), ROOT)
        render_all(exe, cams, gate, a.force)
    meas, sheets = {}, []
    if a.render or a.reanalyse:
        meas = measure(cams)
        numbers = {r["id"]: i + 1 for i, r in enumerate(rows)}
        sheets = contact_sheets([c for c in cams if c["group"] != "reference"] +
                                [c for c in cams if c["group"] == "reference"], numbers)
        sr.save_json(SHEET_DIR / "measure.json", meas)
    elif (SHEET_DIR / "measure.json").exists():
        meas = json.loads((SHEET_DIR / "measure.json").read_text(encoding="utf-8"))
        sheets = sorted(p.relative_to(OUT_DIR.parent.parent).as_posix() for p in SHEET_DIR.glob("*.png"))
    md = write_report(rows, meas, sheets, ROOT, a.assets, cams)
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    (OUT_DIR / "building_inventory.md").write_text(md, encoding="utf-8")
    sr.save_json(OUT_DIR / "building_inventory.json", {"parts": rows, "measure": meas, "errors": errors})
    counts = {v: sum(1 for r in rows if r["verdict"] == v) for v in ("meets", "below", "no scan")}
    for e in errors:
        print("texqa: ERROR " + e)
    print(f"texqa: {len(rows)} parts: {counts['meets']} meet, {counts['below']} below, {counts['no scan']} no scan; "
          f"review/qa/building_inventory.md ({time.perf_counter() - t0:.2f} s)")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
