// facade_life.h - the lived-in clutter on the facades (facade-life agent owns facade_life.cpp).
// Called from BuildScene right after every block is built: satellite dishes, laundry, glazed-in
// loggias, flower boxes, antennas, cables, boarded windows... all in world space, using BlockInfo.
#pragma once
#include "geometry/block_gen.h"
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <cstdint>
#include <vector>

namespace sw::geo {

// ---- Laundry, laid out for a later cloth simulation (additive; BuildScene does not need it) ----
// One garment: a regular grid of (cols + 1) x (rows + 1) particles, row-major, row lineRow along the line.
// The mesh holds it twice, back to back: vertices [firstVertex, +n) are the front side (normal = +side),
// [firstVertex + n, +n) the back side (normal = -side), both in the same particle order, each 1 mm off the
// cloth's mid-surface along its own normal. Particle i is the mid-point of the two copies.
// pinned[c] is true for the particles of lineRow held by a peg; lineT[c] is their arc-length parameter (0..1) on
// the line, so a simulation can move them with the line.
struct LaundryCloth
{
    uint32_t firstVertex = 0, vertexCount = 0; // both sides: vertexCount = 2 * (cols + 1) * (rows + 1)
    uint32_t firstIndex = 0, indexCount = 0;   // triangles of both sides in scene.mesh.indices
    int cols = 0, rows = 0;
    float width = 0, length = 0, seed = 0;     // rest size (m) along the line and down; MAT_CLOTH seed
    V3 side;                                   // unit normal of the front side at rest (horizontal)
    std::vector<V3> rest;                      // (cols + 1) * (rows + 1) rest positions (mid-surface, world)
    std::vector<bool> pinned;                  // per top-row column
    std::vector<float> lineT;                  // per column of lineRow: arc parameter on the line
    int lineRow = 0;                           // the row held by the line (not 0 when the piece is thrown over it)
    int openCells = 0;                         // grid cells without cloth: between trouser legs, beside a sleeve
    int pegs = 0;                              // wooden pegs, meshed after the cloth
    uint32_t firstPegIndex = 0, pegIndexCount = 0;
};

// One line (rope, wire or rack rod): a sagging polyline between two fixed anchors.
struct LaundryLine
{
    std::vector<V3> points;                    // world, points.front() / points.back() are the anchors
    float radius = 0;
    bool ownTube = true;                       // false: hung on a rack rod the block already built
    uint32_t firstVertex = 0, vertexCount = 0; // the line's own tube in the mesh (0 when !ownTube)
    uint32_t firstIndex = 0, indexCount = 0;
    std::vector<LaundryCloth> cloths;
};

void BuildFacadeLife(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene);
// Same, and returns the laundry layout (lines may be null).
void BuildFacadeLife(const Config& cfg, const std::vector<BlockInfo>& blocks, MeshBuilder& b, SceneGeometry& scene,
                     std::vector<LaundryLine>* lines);

} // namespace sw::geo
