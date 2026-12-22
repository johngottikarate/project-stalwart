// scenetracktest [path/to/scene.cfg] - focused tests for the statue, facade and courtyard additions.
#include "geometry/facade_life.h"
#include "geometry/scenery_parts.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace {
using namespace sw;
using namespace sw::geo;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

fs::path FindConfig(const char* executable)
{
    std::error_code ec;
    for (fs::path p = fs::absolute(executable, ec).parent_path(); !p.empty(); p = p.parent_path())
    {
        const auto candidate = p / "data" / "scene.cfg";
        if (fs::is_regular_file(candidate, ec)) return candidate;
        if (p == p.parent_path()) break;
    }
    return "data/scene.cfg";
}

struct Checks
{
    int total = 0;
    int failed = 0;

    void Expect(bool passed, const char* track, const char* condition)
    {
        ++total;
        if (passed) return;
        ++failed;
        std::printf("FAIL [%s] %s\n", track, condition);
    }
};

struct Start
{
    size_t vertex, index;

    explicit Start(const Mesh& mesh) : vertex(mesh.vertices.size()), index(mesh.indices.size()) {}
};

V3 ToV3(const float3& p) { return {p.x, p.y, p.z}; }
bool Finite(V3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

bool InRange(size_t first, size_t count, size_t size)
{
    return first <= size && count <= size - first;
}

bool HasMeshRange(const Mesh& mesh, Start start, size_t firstVertex, size_t vertexCount, size_t firstIndex, size_t indexCount)
{
    if (!vertexCount || !indexCount || indexCount % 3 ||
        firstVertex < start.vertex || !InRange(firstVertex, vertexCount, mesh.vertices.size()) ||
        firstIndex < start.index || !InRange(firstIndex, indexCount, mesh.indices.size()))
        return false;
    for (uint32_t id : std::span(mesh.indices).subspan(firstIndex, indexCount))
        if (id < firstVertex || id - firstVertex >= vertexCount) return false;
    return true;
}

template<class Build>
bool ReplayAppend(Mesh& mesh, Start start, Build rebuild)
{
    static_assert(std::is_trivially_copyable_v<Vertex>); // Packed GPU vertex stream.
    const auto tail = std::span(mesh.vertices).subspan(start.vertex);
    const std::vector<Vertex> vertices(tail.begin(), tail.end());
    const auto added = std::span(mesh.indices).subspan(start.index);
    const std::vector<uint32_t> indices(added.begin(), added.end());
    mesh.vertices.resize(start.vertex);
    mesh.indices.resize(start.index);

    rebuild();

    const auto rerun = std::span(mesh.vertices).subspan(start.vertex);
    return rerun.size() == vertices.size() &&
           (rerun.empty() || std::memcmp(rerun.data(), vertices.data(), rerun.size_bytes()) == 0) &&
           std::ranges::equal(std::span(mesh.indices).subspan(start.index), indices);
}

bool ValidLine(const LaundryLine& line, const Mesh& mesh, Start start)
{
    if (line.points.size() < 2 || !std::ranges::all_of(line.points, Finite) ||
        Length(line.points.back() - line.points.front()) <= 0.0f)
        return false;
    if (line.ownTube)
        return line.radius > 0.0f &&
               HasMeshRange(mesh, start, line.firstVertex, line.vertexCount, line.firstIndex, line.indexCount);
    return line.vertexCount == 0 && line.indexCount == 0;
}

bool ValidCloth(const LaundryCloth& cloth, const Mesh& mesh, Start start)
{
    if (cloth.cols < 1 || cloth.rows < 1) return false;
    const size_t columns = static_cast<size_t>(cloth.cols) + 1;
    const size_t rows = static_cast<size_t>(cloth.rows) + 1;
    const size_t particles = columns * rows;
    if (cloth.rest.size() != particles || cloth.pinned.size() != columns || cloth.lineT.size() != columns ||
        !cloth.pinned.front() || !cloth.pinned.back() || !std::ranges::is_sorted(cloth.lineT) ||
        !std::ranges::all_of(cloth.lineT, [](float u) { return u >= -1e-5f && u <= 1.0f + 1e-5f; }) ||
        cloth.vertexCount != 2 * particles || cloth.openCells < 0 || cloth.lineRow < 0 || cloth.lineRow > cloth.rows ||
        cloth.indexCount != 12 * ((columns - 1) * (rows - 1) - static_cast<size_t>(cloth.openCells)) ||
        !HasMeshRange(mesh, start, cloth.firstVertex, cloth.vertexCount, cloth.firstIndex, cloth.indexCount))
        return false;

    for (size_t i = 0; i < particles; ++i)
    {
        const Vertex& front = mesh.vertices[cloth.firstVertex + i];
        const Vertex& back = mesh.vertices[cloth.firstVertex + particles + i];
        const V3 p = ToV3(front.pos), q = ToV3(back.pos);
        if (front.material != MAT_CLOTH || back.material != MAT_CLOTH || !Finite(p) || !Finite(q) || !Finite(cloth.rest[i]) ||
            Length((p + q) * 0.5f - cloth.rest[i]) > 1e-4f ||
            std::fabs(Length(p - q) - 0.002f) > 1e-4f ||
            !(Length(ToV3(front.normal) + ToV3(back.normal)) <= 1e-4f))
            return false;
    }
    return true;
}

void TestFacade(const Config& cfg, const std::vector<BlockInfo>& blocks, SceneGeometry& scene, Checks& checks)
{
    const Start start(scene.mesh);
    const auto begin = Clock::now();
    auto build = [&](std::vector<LaundryLine>* lines) {
        MeshBuilder b(scene.mesh);
        BuildFacadeLife(cfg, blocks, b, scene, lines);
    };
    std::vector<LaundryLine> lines;
    build(&lines);
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
    size_t garments = 0;
    bool rangesValid = true;
    for (const LaundryLine& line : lines)
    {
        rangesValid &= ValidLine(line, scene.mesh, start);
        garments += line.cloths.size();
        for (const LaundryCloth& cloth : line.cloths) rangesValid &= ValidCloth(cloth, scene.mesh, start);
    }
    std::printf("[facade] %zu lines, %zu garments, %.1f ms generation\n", lines.size(), garments, ms);
    checks.Expect(!lines.empty() && garments > 0, "facade", "the shipped scene emits laundry with anchors");
    checks.Expect(rangesValid, "facade", "anchors, paired cloth surface and mesh ranges agree");
    checks.Expect(ReplayAppend(scene.mesh, start, [&] { build(nullptr); }), "facade",
                  "the vertex and index streams repeat without collecting layout metadata");
}

void TestStatue(const Config& cfg, const ScenerySite& site, SceneGeometry& scene, Checks& checks)
{
    const Start start(scene.mesh);
    const size_t firstMarker = scene.markers.size(), firstLight = scene.lights.size();
    auto build = [&] {
        MeshBuilder b(scene.mesh);
        BuildStatue(cfg, site, b, scene);
    };
    const auto begin = Clock::now();
    build();
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
    auto onSquare = [&](float3 p) {
        return p.x >= site.square.x0 && p.x <= site.square.x1 && p.z >= site.square.z0 && p.z <= site.square.z1;
    };
    const auto markers = std::span(scene.markers).subspan(firstMarker);
    const auto lights = std::span(scene.lights).subspan(firstLight);
    checks.Expect(markers.size() == 1 && markers.front().name == "statue" && onSquare(markers.front().pos) &&
                  markers.front().pos.y > site.groundY + cfg.Num("statue", "plinth_height", 2.92f),
                  "statue", "head marker is above the plinth in the planned square");
    checks.Expect(lights.size() == 1 && onSquare(lights.front().pos) && lights.front().range > 0.0f,
                  "statue", "monument light is in the planned square");
    const auto added = std::span(scene.mesh.vertices).subspan(start.vertex);
    checks.Expect(std::ranges::any_of(added, [](const Vertex& v) { return v.material == MAT_STATUE; }) &&
                  HasMeshRange(scene.mesh, start, start.vertex, added.size(), start.index, scene.mesh.indices.size() - start.index),
                  "statue", "bronze geometry references vertices emitted by this track");
    std::printf("[statue] %zu vertices, %.1f ms generation\n", added.size(), ms);
    scene.markers.resize(firstMarker);
    scene.lights.resize(firstLight);
    checks.Expect(ReplayAppend(scene.mesh, start, build), "statue", "the vertex and index streams repeat");
}

void TestCourtyard(const Config& cfg, const ScenerySite& site, SceneGeometry& scene, Checks& checks)
{
    const Start start(scene.mesh);
    auto build = [&](std::vector<CourtyardObject>* objects) {
        MeshBuilder b(scene.mesh);
        BuildCourtyardLife(cfg, site, b, scene, objects);
    };
    std::vector<CourtyardObject> objects;
    const auto begin = Clock::now();
    build(&objects);
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
    size_t objectsWithInvalidGeometry = 0;
    size_t nextVertex = start.vertex, nextIndex = start.index;
    for (const auto& object : objects)
    {
        if (object.name.empty() || !Finite(object.position) || !Finite(object.halfExtent) ||
            !std::isfinite(object.yaw) || object.halfExtent.x <= 0 || object.halfExtent.y <= 0 || object.halfExtent.z <= 0 ||
            object.firstVertex != nextVertex || object.firstIndex != nextIndex ||
            !HasMeshRange(scene.mesh, start, object.firstVertex, object.vertexCount, object.firstIndex, object.indexCount))
            ++objectsWithInvalidGeometry;
        nextVertex += object.vertexCount;
        nextIndex += object.indexCount;
    }
    std::printf("[courtyard] %zu objects, %.1f ms generation\n", objects.size(), ms);
    checks.Expect(!objects.empty(), "courtyard", "the shipped layout emits objects");
    checks.Expect(objectsWithInvalidGeometry == 0 && nextVertex == scene.mesh.vertices.size() &&
                  nextIndex == scene.mesh.indices.size(), "courtyard", "object ranges describe all emitted geometry");
    checks.Expect(ReplayAppend(scene.mesh, start, [&] { build(nullptr); }), "courtyard",
                  "the vertex and index streams repeat without collecting object metadata");
}

} // namespace

int main(int argc, char** argv)
{
    const fs::path configPath = argc > 1 ? fs::path(argv[1]) : FindConfig(argv[0]);
    sw::Config cfg;
    std::string error;
    if (!cfg.Load(configPath.string(), &error))
    {
        std::printf("scenetracktest: %s\n", error.c_str());
        return 2;
    }

    sw::SceneGeometry scene;
    std::vector<sw::geo::BlockInfo> blocks;
    auto sections = cfg.SectionsWithPrefix("block.");
    std::stable_partition(sections.begin(), sections.end(), [](const auto& section) { return section == "block.main"; });
    if (sections.empty())
    {
        std::puts("scenetracktest: expected at least one [block.*] section");
        return 2;
    }
    sw::geo::MeshBuilder builder(scene.mesh);
    for (const auto& section : sections)
        blocks.push_back(sw::geo::BuildBlock(cfg, section, section == "block.main" || blocks.empty(), builder, scene));

    Checks checks;
    const auto site = sw::geo::ComputeSite(cfg, blocks);
    TestFacade(cfg, blocks, scene, checks);
    {
        sw::geo::MeshBuilder squareBuilder(scene.mesh);
        sw::geo::BuildSquare(cfg, site, squareBuilder, scene);
    }
    TestStatue(cfg, site, scene, checks);
    {
        sw::geo::MeshBuilder treeBuilder(scene.mesh), propBuilder(scene.mesh);
        sw::geo::BuildTrees(cfg, site, treeBuilder, scene);
        sw::geo::BuildProps(cfg, site, propBuilder, scene);
    }
    TestCourtyard(cfg, site, scene, checks);
    std::printf("scenetracktest: %d checks, %d failed\n", checks.total, checks.failed);
    return checks.failed ? 1 : 0;
}
