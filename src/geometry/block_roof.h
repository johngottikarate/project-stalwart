// block_roof.h - roofs and the floors people walk on, for the block generator (block_gen.cpp calls these).
// Shapes come from the fields in src/shared/roof_shared.h, which the shader (shaders/roof_floor.hlsli) reads too.
#pragma once
#include "geometry/mesh_builder.h"
#include <vector>

namespace sw::geo {

// A flight of precast entrance steps ending in a landing at the door, in the builder's local frame.
// Reference: the 1967 I-515/5 entrance in review/shading/refphotos/moscow_i-515_entrance_door.jpg: precast steps
// with an L50x50 steel angle cast into the nosing, the concrete spalled below the angle by rust and knocks, the
// treads walked grey down the middle.
struct PorchSteps
{
    V3 base;               // ground point under the middle of the landing's back edge (the tower face, door axis)
    V3 right;              // along the steps (unit, horizontal)
    V3 out;                // away from the door (unit, horizontal)
    float halfWidth = 1.05f; // the flight; with the 0.2 m cheeks the porch keeps its 2.5 m width
    float rise = 0.15f;    // every riser
    float going = 0.30f;   // every tread except the landing
    float landing = 1.10f; // landing depth in front of the door
    int risers = 3;        // the last riser carries the landing
    float traffic = 1.0f;  // Footfall scale (roof_shared.h)
    float seed = 0.0f;     // 0..1, picks the chips and which nosings carry an angle
    uint32_t angleMask = 0;// bit k: element k's nosing carries a steel angle (0 = choose from the seed)
    float sink = 0.0f;     // the blocks reach this far below `base` (into the path)
    float cheek = 0.20f;   // cast cheek walls outside +-halfWidth (0: none, and no handrail)
    float cheekProud = 0.30f; // the cheek beside the landing stands this far above it
};

// Emits the steps (MAT_TREAD, steel angles MAT_RUST_METAL). Leaves the builder's state as it found it except for
// material, seed, panel and flags, which it resets to MAT_CONCRETE / 0 / nullptr / 0. Returns the elements' outer box.
void BuildPorchSteps(MeshBuilder& b, const PorchSteps& s, V3* boxMin = nullptr, V3* boxMax = nullptr);

// The nosing profile of one column (for tests): the arris loss (m, horizontal and vertical) at `across` on element k.
struct NosingWear { float chip = 0, round = 0, dish = 0, spall = 0; };
NosingWear PorchNosingWear(const PorchSteps& s, int k, float across);
uint32_t PorchAngleMask(const PorchSteps& s);

} // namespace sw::geo
