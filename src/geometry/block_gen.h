// block_gen.h - the precast panel block generator ([block.*] sections).
#pragma once
#include "geometry/mesh_builder.h"
#include "interfaces.h"
#include <string>
#include <vector>

namespace sw::geo {

struct BlockInfo
{
    std::string name;
    Xform xf;
    float length = 0, depth = 0;
    float roofY = 0, parapetTopY = 0;
    std::vector<float> entranceX; // local x of each stair bay centre (courtyard side)
};

// Generates one block into the builder (sets b.xf), appends lights and markers.
BlockInfo BuildBlock(const Config& cfg, const std::string& section, bool isMain, MeshBuilder& b, SceneGeometry& scene);

} // namespace sw::geo
