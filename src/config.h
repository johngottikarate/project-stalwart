// config.h - a tiny INI-style reader for data/scene.cfg.
//   [section.name]
//   key = value            ; or # starts a comment
// Values are read on demand as numbers, vectors ("x, y, z") or strings.
#pragma once
#include "shared/shader_shared.h"
#include <map>
#include <string>
#include <vector>

namespace sw {

class Config
{
public:
    bool Load(const std::string& path, std::string* error = nullptr);

    bool Has(const std::string& section, const std::string& key) const;
    std::string Str(const std::string& section, const std::string& key, const std::string& def = "") const;
    float  Num(const std::string& section, const std::string& key, float def = 0.0f) const;
    int    Int(const std::string& section, const std::string& key, int def = 0) const;
    float2 Vec2(const std::string& section, const std::string& key, float2 def = {0, 0}) const;
    float3 Vec3(const std::string& section, const std::string& key, float3 def = {0, 0, 0}) const;
    std::vector<float> List(const std::string& section, const std::string& key) const;

    // Sections in file order whose name starts with prefix (e.g. "shot." or "material.").
    std::vector<std::string> SectionsWithPrefix(const std::string& prefix) const;
    // Keys of one section in file order.
    std::vector<std::string> Keys(const std::string& section) const;

private:
    struct Section { std::string name; std::vector<std::pair<std::string, std::string>> kv; };
    std::vector<Section> sections_;
    const std::string* Find(const std::string& section, const std::string& key) const;
};

} // namespace sw
