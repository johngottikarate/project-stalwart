// scene_build.cpp - sw::BuildScene: blocks, then courtyard scenery, then the baked ambient visibility.
#include "geometry/ao_bake.h"
#include "geometry/block_gen.h"
#include "geometry/facade_life.h"
#include "geometry/interior.h"
#include "geometry/mesh_builder.h"
#include "geometry/scenery.h"
#include "interfaces.h"
#include "shared/light_desc.h"
#include <algorithm>
#include <chrono>
#include <cstdio>

namespace sw {

SceneGeometry BuildScene(const Config& cfg)
{
    return BuildScene(cfg, 0);
}

SceneGeometry BuildScene(const Config& cfg, uint32_t droppedCircuit)
{
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();

    SceneGeometry scene;
    scene.mesh.vertices.reserve(1u << 20);
    scene.mesh.indices.reserve(3u << 20);
    geo::MeshBuilder b(scene.mesh);

    // Blocks: [block.main] first (it carries the hero window and entrance markers), then the rest in file order.
    std::vector<std::string> sections = cfg.SectionsWithPrefix("block.");
    std::stable_partition(sections.begin(), sections.end(), [](const std::string& s) { return s == "block.main"; });
    std::vector<geo::BlockInfo> blocks;
    for (size_t i = 0; i < sections.size(); ++i)
    {
        bool isMain = sections[i] == "block.main" || (i == 0 && !cfg.Has("block.main", "floors"));
        blocks.push_back(geo::BuildBlock(cfg, sections[i], isMain, b, scene));
    }
    b.xf = geo::Xform{};
    geo::BuildFacadeLife(cfg, blocks, b, scene);
    b.xf = geo::Xform{};
    geo::BuildInteriors(cfg, blocks, b, scene);
    b.xf = geo::Xform{};
    b.panel = nullptr;
    b.facade = false;
    b.flags = 0;
    const size_t blockVerts = scene.mesh.vertices.size(), blockTris = scene.mesh.indices.size() / 3;

    geo::BuildScenery(cfg, blocks, b, scene);
    b.xf = geo::Xform{};
    const auto t1 = Clock::now();

    if (b.boundsMin.x <= b.boundsMax.x)
    {
        scene.boundsMin = {b.boundsMin.x, b.boundsMin.y, b.boundsMin.z};
        scene.boundsMax = {b.boundsMax.x, b.boundsMax.y, b.boundsMax.z};
    }
    else
    {
        scene.boundsMin = {0, 0, 0};
        scene.boundsMax = {0, 0, 0};
    }

    // Transparent triangles (glassware, panes in front of modelled rooms) move to their own list before the
    // bake, so they neither cast sun shadows nor block ambient visibility into the rooms behind them.
    {
        std::vector<uint32_t> opaque;
        opaque.reserve(scene.mesh.indices.size());
        const std::vector<Vertex>& vs = scene.mesh.vertices;
        for (size_t t = 0; t + 2 < scene.mesh.indices.size(); t += 3)
        {
            const Vertex& v = vs[scene.mesh.indices[t]];
            const bool transparent = v.material == MAT_GLASSWARE ||
                                     (v.material == MAT_GLASS && (v.flags & VF_REAL_INTERIOR) != 0u);
            std::vector<uint32_t>& dst = transparent ? scene.transparentIndices : opaque;
            dst.insert(dst.end(), scene.mesh.indices.begin() + t, scene.mesh.indices.begin() + t + 3);
        }
        scene.mesh.indices.swap(opaque);
    }

    geo::AoSettings ao;
    ao.rays = std::max(1, cfg.Int("weather", "ao_rays", 48));
    ao.maxDistance = cfg.Num("weather", "ao_distance", ao.maxDistance);
    geo::AoStats st = geo::BakeAmbientVisibility(scene.mesh, ao);
    geo::BuildLightBake(scene, cfg, droppedCircuit);
    // Preserve fixture ownership, light order and static shadow resources in
    // reference captures. The dropped sources never contribute to the bake.
    if (droppedCircuit != 0)
        for (auto& light : scene.lights)
            if (LightCircuit(light) == droppedCircuit) light.routing |= 64u;
    const auto t2 = Clock::now();

    const double genS = std::chrono::duration<double>(t1 - t0).count();
    const double allS = std::chrono::duration<double>(t2 - t0).count();
    std::printf("[geometry] blocks: %zu (%zu verts, %zu tris); total %zu verts, %zu opaque + %zu transparent tris; "
                "%zu lights, %zu markers\n",
                blocks.size(), blockVerts, blockTris, scene.mesh.vertices.size(), scene.mesh.indices.size() / 3,
                scene.transparentIndices.size() / 3, scene.lights.size(), scene.markers.size());
    std::printf("[geometry] generate %.2f s; AO bake %.2f s (BVH %.2f s, %zu nodes, %d rays/vertex, mean ao %.3f); total %.2f s\n",
                genS, st.seconds, st.bvhSeconds, st.bvhNodes, ao.rays, static_cast<double>(st.meanAo), allS);
    std::printf("[geometry] bounds (%.1f, %.1f, %.1f) - (%.1f, %.1f, %.1f)\n", scene.boundsMin.x, scene.boundsMin.y,
                scene.boundsMin.z, scene.boundsMax.x, scene.boundsMax.y, scene.boundsMax.z);
    std::fflush(stdout);
    return scene;
}

} // namespace sw
