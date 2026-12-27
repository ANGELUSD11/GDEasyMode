#pragma once

#include <Geode/Result.hpp>
#include <asp/fs/Path.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace gdeasy {

struct ParsedEasyLevel {
    std::string levelString;
    std::optional<std::string> songIDs;
    std::optional<std::string> sfxIDs;
    asp::fs::Path sourcePath;
};

class EasyLevelRegistry {
public:
    static EasyLevelRegistry& get();

    // Scans bundled mod resources using geode::utils::file::readDirectory and asp::fs::Path.
    void reloadFromResources(asp::fs::Path const& resourcesDir);

    // Returns parsed easy level data for an official level ID (1..22, 5001..5004), or nullptr.
    ParsedEasyLevel const* getForLevel(int levelID) const;

    bool hasReplacement(int levelID) const;
    std::size_t count() const noexcept { return m_levels.size(); }

    // Parses a .gdlvl file using geode::utils::file::readBinary and geode::Result.
    static geode::Result<ParsedEasyLevel> parseGdlvlFile(asp::fs::PathView filePath);

    // Resolves an official level ID from a filename stem using geode::utils::numFromString / string utils.
    static geode::Result<int> resolveOfficialLevelID(std::string_view stem);

private:
    EasyLevelRegistry() = default;
    std::unordered_map<int, ParsedEasyLevel> m_levels;
};

} // namespace gdeasy
