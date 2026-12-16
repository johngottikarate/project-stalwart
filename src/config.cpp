#include "config.h"
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace sw {

static std::string Trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool Config::Load(const std::string& path, std::string* error)
{
    std::ifstream f(path);
    if (!f) { if (error) *error = "cannot open " + path; return false; }
    sections_.clear();
    sections_.push_back({"", {}});
    std::string line;
    int lineNo = 0;
    while (std::getline(f, line))
    {
        ++lineNo;
        size_t c = line.find_first_of(";#");
        if (c != std::string::npos) line = line.substr(0, c);
        line = Trim(line);
        if (line.empty()) continue;
        if (line.front() == '[')
        {
            if (line.back() != ']') { if (error) *error = path + ":" + std::to_string(lineNo) + ": bad section"; return false; }
            sections_.push_back({Trim(line.substr(1, line.size() - 2)), {}});
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) { if (error) *error = path + ":" + std::to_string(lineNo) + ": expected key = value"; return false; }
        sections_.back().kv.emplace_back(Trim(line.substr(0, eq)), Trim(line.substr(eq + 1)));
    }
    return true;
}

const std::string* Config::Find(const std::string& section, const std::string& key) const
{
    for (const auto& s : sections_)
        if (s.name == section)
            for (auto it = s.kv.rbegin(); it != s.kv.rend(); ++it)
                if (it->first == key) return &it->second;
    return nullptr;
}

bool Config::Has(const std::string& s, const std::string& k) const { return Find(s, k) != nullptr; }

std::string Config::Str(const std::string& s, const std::string& k, const std::string& def) const
{
    const std::string* v = Find(s, k);
    return v ? *v : def;
}

std::vector<float> Config::List(const std::string& s, const std::string& k) const
{
    std::vector<float> out;
    const std::string* v = Find(s, k);
    if (!v) return out;
    std::string item;
    std::stringstream ss(*v);
    while (std::getline(ss, item, ','))
    {
        item = Trim(item);
        if (!item.empty()) out.push_back(std::strtof(item.c_str(), nullptr));
    }
    return out;
}

float Config::Num(const std::string& s, const std::string& k, float def) const
{
    const std::string* v = Find(s, k);
    return v ? std::strtof(v->c_str(), nullptr) : def;
}

int Config::Int(const std::string& s, const std::string& k, int def) const
{
    const std::string* v = Find(s, k);
    return v ? std::atoi(v->c_str()) : def;
}

float2 Config::Vec2(const std::string& s, const std::string& k, float2 def) const
{
    auto l = List(s, k);
    return l.size() >= 2 ? float2{l[0], l[1]} : def;
}

float3 Config::Vec3(const std::string& s, const std::string& k, float3 def) const
{
    auto l = List(s, k);
    return l.size() >= 3 ? float3{l[0], l[1], l[2]} : def;
}

std::vector<std::string> Config::SectionsWithPrefix(const std::string& prefix) const
{
    std::vector<std::string> out;
    for (const auto& s : sections_)
        if (s.name.compare(0, prefix.size(), prefix) == 0) out.push_back(s.name);
    return out;
}

std::vector<std::string> Config::Keys(const std::string& section) const
{
    std::vector<std::string> out;
    for (const auto& s : sections_)
        if (s.name == section)
            for (const auto& kv : s.kv) out.push_back(kv.first);
    return out;
}

} // namespace sw
