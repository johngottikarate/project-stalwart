// depth_mesh.h - the opaque triangles for draws that only need depth (engine track).
// A scene vertex is 112 bytes and is repeated wherever a normal, a uv or a panel changes. Depth needs the position
// alone, so the prepass, the sun map and the lamp faces read this list instead: every distinct position once (12 bytes)
// and a second index list in the same triangle order. Same order and same bits, so depth values and the stretches of
// visible_runs.h hold for both lists; the GPU transforms fewer vertices and reads a fraction of the memory.
// CPU only and header-only: tools/runstest.cpp checks that every index leads to the same position bits.
#pragma once
#include "shared/shader_shared.h"
#include <cstdint>
#include <cstring>
#include <vector>

namespace sw {

struct DepthMesh
{
    std::vector<float3> positions;
    std::vector<uint32_t> indices;
};

template <class Vtx>
inline DepthMesh BuildDepthMesh(const std::vector<Vtx>& verts, const std::vector<uint32_t>& idx)
{
    DepthMesh mesh;
    mesh.indices.resize(idx.size());
    size_t size = 1024;
    while (size < verts.size() * 2) size *= 2;
    constexpr uint32_t kNone = 0xffffffffu;
    std::vector<uint32_t> table(size, kNone);          // open addressing: hash of the 96 bits -> position index
    std::vector<uint32_t> remap(verts.size(), kNone);  // in order of first use, which suits the vertex cache
    mesh.positions.reserve(verts.size() / 2);
    for (size_t i = 0; i < idx.size(); ++i)
    {
        uint32_t& known = remap[idx[i]];
        if (known == kNone)
        {
            const float3 p = verts[idx[i]].pos;
            uint32_t b[3];
            std::memcpy(b, &p, sizeof(b));
            uint64_t h = (b[0] * 0x9E3779B97F4A7C15ull) ^ (b[1] * 0xC2B2AE3D27D4EB4Full) ^ (b[2] * 0x165667B19E3779F9ull);
            h ^= h >> 29;
            for (size_t at = h & (size - 1);; at = (at + 1) & (size - 1))
            {
                if (table[at] == kNone)
                {
                    table[at] = static_cast<uint32_t>(mesh.positions.size());
                    mesh.positions.push_back(p);
                }
                else if (std::memcmp(&mesh.positions[table[at]], &p, sizeof(p)) != 0) continue;
                known = table[at];
                break;
            }
        }
        mesh.indices[i] = known;
    }
    return mesh;
}

} // namespace sw
