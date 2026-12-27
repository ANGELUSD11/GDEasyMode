#include "GdlvlParser.hpp"

#include <Geode/Geode.hpp>
#include <Geode/cocos/support/zip_support/ZipUtils.h>
#include <Geode/utils/file.hpp>
#include <Geode/utils/general.hpp>
#include <Geode/utils/string.hpp>

#include <cctype>
#include <vector>

using namespace geode::prelude;

namespace gdeasy {

namespace {

constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";
constexpr std::string_view kWhitespace = " \t\r\n";

std::string cleanTrim(std::string_view sv) {
    if (string::startsWith(sv, kUtf8Bom)) {
        sv.remove_prefix(kUtf8Bom.size());
    }
    return string::trim(std::string(sv), kWhitespace);
}

// Normalizes standard Base64 (+, /) and strips internal whitespace using geode::utils::string
// so ZipUtils::decompressString decodes both standard Base64 and URL-safe Base64 cleanly.
std::string normalizeBase64Url(std::string_view sv) {
    std::string out = string::remove(sv, kWhitespace);
    string::replaceIP(out, "+", "-");
    string::replaceIP(out, "/", "_");
    return out;
}

// Fast O(N) non-recursive plist tag extractor (safe on multi-MB k4 level strings).
std::optional<std::string> extractPlistStringValue(std::string_view xml, std::string_view keyName) {
    std::string const needle = fmt::format("<k>{}</k>", keyName);

    std::size_t keyPos = xml.find(needle);
    if (keyPos == std::string_view::npos) {
        return std::nullopt;
    }

    std::size_t pos = keyPos + needle.size();
    while (pos < xml.size() && string::contains(kWhitespace, xml[pos])) {
        ++pos;
    }

    auto rem = xml.substr(pos);
    if (string::startsWith(rem, "<s/>") || string::startsWith(rem, "<s />")) {
        return std::string{};
    }
    if (!string::startsWith(rem, "<s>")) {
        return std::nullopt;
    }
    pos += 3;

    std::size_t closePos = xml.find("</s>", pos);
    if (closePos == std::string_view::npos) {
        return std::nullopt;
    }

    return cleanTrim(xml.substr(pos, closePos - pos));
}

bool looksLikeRawLevelObjects(std::string_view s) {
    return string::startsWith(s, "kS") ||
           string::startsWith(s, "kA") ||
           (string::contains(s, ';') && string::contains(s, "1,"));
}

std::string normalizeSlug(std::string_view s) {
    std::string slug = string::toLower(
        string::filter(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")
    );
    if (slug.size() > 4 && string::endsWith(slug, "easy")) {
        slug.resize(slug.size() - 4);
    }
    if (slug.size() > 4 && string::startsWith(slug, "easy")) {
        slug.erase(0, 4);
    }
    return slug;
}

} // namespace

EasyLevelRegistry& EasyLevelRegistry::get() {
    static EasyLevelRegistry instance;
    return instance;
}

Result<int> EasyLevelRegistry::resolveOfficialLevelID(std::string_view stem) {
    // 1. Leading numeric ID via geode::utils::numFromString (e.g. "1", "14_Clubstep", "5001")
    std::size_t digitEnd = 0;
    while (digitEnd < stem.size() && std::isdigit(static_cast<unsigned char>(stem[digitEnd]))) {
        ++digitEnd;
    }
    if (digitEnd > 0) {
        GEODE_UNWRAP_INTO(int parsedID, numFromString<int>(stem.substr(0, digitEnd)));
        if (parsedID > 0) {
            return Ok(parsedID);
        }
    }

    // 2. Official level name slug fallback (e.g. "Stereo Madness.gdlvl", "Theory of Everyth 2.gdlvl")
    std::string const slug = normalizeSlug(stem);
    if (slug.empty()) {
        return Err("Filename stem is empty");
    }

    struct NameEntry {
        std::string_view slug;
        int id;
    };
    static constexpr NameEntry kOfficialNames[] = {
        {"theoryofeverything2", 18},
        {"theoryofeveryth2", 18},
        {"toe2", 18},
        {"stereomadness", 1},
        {"backontrack", 2},
        {"polargeist", 3},
        {"dryout", 4},
        {"baseafterbase", 5},
        {"cantletgo", 6},
        {"jumper", 7},
        {"timemachine", 8},
        {"cycles", 9},
        {"xstep", 10},
        {"clutterfunk", 11},
        {"theoryofeverything", 12},
        {"toe", 12},
        {"electromanadventures", 13},
        {"electromanadventure", 13},
        {"electroman", 13},
        {"clubstep", 14},
        {"electrodynamix", 15},
        {"hexagonforce", 16},
        {"blastprocessing", 17},
        {"geometricaldominator", 19},
        {"deadlocked", 20},
        {"fingerdash", 21},
        {"dash", 22},
        {"thetower", 5001},
        {"thesewers", 5002},
        {"thecellar", 5003},
        {"thesecrethollow", 5004},
    };

    for (auto const& entry : kOfficialNames) {
        if (slug == entry.slug) {
            return Ok(entry.id);
        }
    }
    return Err(fmt::format("Unrecognized official level name '{}'", stem));
}

Result<ParsedEasyLevel> EasyLevelRegistry::parseGdlvlFile(asp::fs::PathView filePath) {
    GEODE_UNWRAP_INTO(
        ByteVector rawBytes,
        file::readBinary(filePath).mapErr([&](auto const& err) {
            return fmt::format("Failed reading '{}': {}", filePath, err);
        })
    );

    if (rawBytes.empty()) {
        return Err(fmt::format("Empty .gdlvl file: '{}'", filePath));
    }

    std::string xmlContent;

    // Case 1: Raw binary Gzip (0x1F 0x8B) or Zlib (0x78)
    if (rawBytes.size() >= 2 &&
        ((rawBytes[0] == 0x1F && rawBytes[1] == 0x8B) || rawBytes[0] == 0x78)) {
        xmlContent = cocos2d::ZipUtils::decompressString2(
            rawBytes.data(),
            false,
            static_cast<int>(rawBytes.size()),
            0
        );
    } else {
        std::string_view asText(reinterpret_cast<char const*>(rawBytes.data()), rawBytes.size());
        std::string trimmed = cleanTrim(asText);
        if (trimmed.empty()) {
            return Err(fmt::format("Whitespace-only .gdlvl file: '{}'", filePath));
        }

        if (trimmed.front() == '<') {
            // Case 2: Plain XML (.gmd / uncompressed plist)
            xmlContent = std::move(trimmed);
        } else if (looksLikeRawLevelObjects(trimmed)) {
            // Case 3: Uncompressed raw GD level object string
            return Ok(ParsedEasyLevel{
                .levelString = std::move(trimmed),
                .sourcePath = asp::fs::Path{filePath},
            });
        } else {
            // Case 4: Standard .gdlvl (Base64 / Base64url + Gzip compressed XML plist)
            std::string normalizedB64 = normalizeBase64Url(trimmed);
            std::string inflated = cleanTrim(cocos2d::ZipUtils::decompressString(normalizedB64, false, 0));
            if (inflated.empty()) {
                return Err(fmt::format("Failed to inflate Base64+Gzip payload in '{}'", filePath));
            }

            if (inflated.front() == '<') {
                xmlContent = std::move(inflated);
            } else if (looksLikeRawLevelObjects(inflated)) {
                return Ok(ParsedEasyLevel{
                    .levelString = std::move(normalizedB64),
                    .sourcePath = asp::fs::Path{filePath},
                });
            } else {
                return Err(fmt::format("Unrecognized decompressed payload in '{}'", filePath));
            }
        }
    }

    auto k4 = extractPlistStringValue(xmlContent, "k4");
    if (!k4.has_value() || k4->empty()) {
        return Err(fmt::format("Missing or empty <k>k4</k> level string in '{}'", filePath));
    }

    ParsedEasyLevel parsed;
    parsed.levelString = looksLikeRawLevelObjects(*k4) ? std::move(*k4) : normalizeBase64Url(*k4);
    parsed.songIDs = extractPlistStringValue(xmlContent, "k104");
    parsed.sfxIDs = extractPlistStringValue(xmlContent, "k105");
    parsed.sourcePath = asp::fs::Path{filePath};
    return Ok(std::move(parsed));
}

void EasyLevelRegistry::reloadFromResources(asp::fs::Path const& resourcesDir) {
    m_levels.clear();

    auto entriesRes = file::readDirectory(resourcesDir, true);
    if (!entriesRes) {
        log::warn("Could not read mod resources directory '{}': {}", resourcesDir, entriesRes.unwrapErr());
        return;
    }

    for (asp::fs::Path const& path : entriesRes.unwrap()) {
        auto extOpt = path.extension();
        if (!extOpt.has_value()) {
            continue;
        }
        std::string_view ext = *extOpt;
        if (!string::equalsIgnoreCase(ext, "gdlvl") && !string::equalsIgnoreCase(ext, ".gdlvl") &&
            !string::equalsIgnoreCase(ext, "gmd") && !string::equalsIgnoreCase(ext, ".gmd")) {
            continue;
        }

        auto stemOpt = path.stem();
        if (!stemOpt.has_value()) {
            continue;
        }

        auto idRes = resolveOfficialLevelID(*stemOpt);
        if (!idRes) {
            log::warn("Skipping '{}': {}", path, idRes.unwrapErr());
            continue;
        }

        auto parsedRes = parseGdlvlFile(path);
        if (!parsedRes) {
            log::error("{}", parsedRes.unwrapErr());
            continue;
        }

        int const levelID = idRes.unwrap();
        log::info("Indexed easy official level {} from '{}'", levelID, path.filename().value_or(path.view()));
        m_levels[levelID] = std::move(parsedRes).unwrap();
    }

    log::info("GDEasyMod indexed {} easy official level(s).", m_levels.size());
}

ParsedEasyLevel const* EasyLevelRegistry::getForLevel(int levelID) const {
    auto it = m_levels.find(levelID);
    return it != m_levels.end() ? &it->second : nullptr;
}

bool EasyLevelRegistry::hasReplacement(int levelID) const {
    return m_levels.contains(levelID);
}

} // namespace gdeasy
