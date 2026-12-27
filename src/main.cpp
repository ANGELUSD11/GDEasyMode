#include "GdlvlParser.hpp"

#include <Geode/Geode.hpp>
#include <Geode/modify/GJGameLevel.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/modify/GameStatsManager.hpp>
#include <Geode/modify/LevelPage.hpp>
#include <Geode/modify/LevelTools.hpp>
#include <Geode/modify/LocalLevelManager.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/utils/cocos.hpp>
#include <Geode/utils/string.hpp>

#include <algorithm>
#include <string>
#include <unordered_map>

using namespace geode::prelude;
using namespace gdeasy;

namespace {

constexpr std::string_view kEasyTagSuffix = " (Easy)";
constexpr std::string_view kLegacyEasyTagSuffix = " [Easy]";

struct VanillaAudioMeta {
    std::string songIDs;
    std::string sfxIDs;
};

struct LevelProgressSnapshot {
    int normalPercent = 0;
    int newNormalPercent2 = 0;
    int orbCompletion = 0;
    int practicePercent = 0;
    int firstCoin = 0;
    int secondCoin = 0;
    int thirdCoin = 0;
    int coinsVerified = 0;
    int bestTime = 0;
    int bestPoints = 0;
};

bool g_modEnabled = true;
bool g_safeModeEnabled = true;
bool g_showEasyTag = true;
std::unordered_map<int, VanillaAudioMeta> g_vanillaAudioMeta;

template <class ModifySelf>
void checkPriority(ModifySelf& self, ModifyResult<> res, std::string_view hookName) {
    (void)self;
    if (!res) {
        log::warn("Failed to set hook priority for {}: {}", hookName, res.unwrapErr());
    }
}

bool isOfficialMainLevel(GJGameLevel* level) {
    if (!level) {
        return false;
    }
    return level->m_levelType == GJLevelType::Main || level->m_levelType == GJLevelType::Default;
}

bool isReplacedOfficialLevel(GJGameLevel* level) {
    if (!g_modEnabled || !isOfficialMainLevel(level)) {
        return false;
    }
    int const id = level->m_levelID.value();
    return id > 0 && EasyLevelRegistry::get().hasReplacement(id);
}

// Self-heals any legacy " [Easy]" / " (Easy)" suffix persisted in GLM_01 (CCGameManager.dat).
void sanitizePersistedLevelName(GJGameLevel* level) {
    if (!level) {
        return;
    }
    bool stripped = true;
    while (stripped) {
        stripped = false;
        if (string::endsWith(level->m_levelName, kEasyTagSuffix)) {
            level->m_levelName.resize(level->m_levelName.size() - kEasyTagSuffix.size());
            stripped = true;
        } else if (string::endsWith(level->m_levelName, kLegacyEasyTagSuffix)) {
            level->m_levelName.resize(level->m_levelName.size() - kLegacyEasyTagSuffix.size());
            stripped = true;
        }
    }
}

void invalidateCachedMainLevelStrings() {
    auto* glm = GameLevelManager::sharedState();
    if (!glm || !glm->m_mainLevels) {
        return;
    }
    auto* keys = glm->m_mainLevels->allKeys();
    if (!keys) {
        return;
    }
    for (auto* keyObj : CCArrayExt<CCString*>(keys)) {
        if (!keyObj) {
            continue;
        }
        if (auto* level = typeinfo_cast<GJGameLevel*>(glm->m_mainLevels->objectForKey(keyObj->getCString()))) {
            sanitizePersistedLevelName(level);
            level->m_levelString.clear();
            int const id = level->m_levelID.value();
            if (auto it = g_vanillaAudioMeta.find(id); it != g_vanillaAudioMeta.end()) {
                level->m_songIDs = it->second.songIDs;
                level->m_sfxIDs = it->second.sfxIDs;
            }
        }
    }
}

LevelProgressSnapshot captureSnapshot(GJGameLevel* level) {
    LevelProgressSnapshot snap;
    if (!level) {
        return snap;
    }
    snap.normalPercent = level->m_normalPercent.value();
    snap.newNormalPercent2 = level->m_newNormalPercent2.value();
    snap.orbCompletion = level->m_orbCompletion.value();
    snap.practicePercent = level->m_practicePercent;
    snap.firstCoin = level->m_firstCoinVerified.value();
    snap.secondCoin = level->m_secondCoinVerified.value();
    snap.thirdCoin = level->m_thirdCoinVerified.value();
    snap.coinsVerified = level->m_coinsVerified.value();
    snap.bestTime = level->m_bestTime;
    snap.bestPoints = level->m_bestPoints;
    return snap;
}

void restoreSnapshot(GJGameLevel* level, LevelProgressSnapshot const& snap) {
    if (!level) {
        return;
    }
    level->m_normalPercent = snap.normalPercent;
    level->m_newNormalPercent2 = snap.newNormalPercent2;
    level->m_orbCompletion = snap.orbCompletion;
    level->m_practicePercent = snap.practicePercent;
    level->m_firstCoinVerified = snap.firstCoin;
    level->m_secondCoinVerified = snap.secondCoin;
    level->m_thirdCoinVerified = snap.thirdCoin;
    level->m_coinsVerified = snap.coinsVerified;
    level->m_bestTime = snap.bestTime;
    level->m_bestPoints = snap.bestPoints;
}

} // namespace

// Forward declaration check via PlayLayer::get() (immune to CCTransition init/onExit overlap races).
class $modify(EasyPlayLayer, PlayLayer) {
    struct Fields {
        bool isEasySession = false;
        bool safeProtected = false;
        LevelProgressSnapshot snapshot{};
        VanillaAudioMeta savedAudio{};
        bool hadAudioOverride = false;
    };

    static void onModify(auto& self) {
        // Run Pre-init early so downstream mods (Globed, Eclipse, GDUtils) see the replaced m_levelString
        checkPriority(self, self.setHookPriorityPre("PlayLayer::init", Priority::Early), "PlayLayer::init");
        // Sanitize showNewBest reward args before downstream UI/multiplayer hooks inspect them
        checkPriority(self, self.setHookPriorityPre("PlayLayer::showNewBest", Priority::Early), "PlayLayer::showNewBest");
        // Guard 2.2091 Death Tracker writes before any other hook
        checkPriority(self, self.setHookPriorityPre("PlayLayer::dtBumpCell", Priority::First), "PlayLayer::dtBumpCell");
        checkPriority(self, self.setHookPriorityPre("PlayLayer::dtFlushCells", Priority::First), "PlayLayer::dtFlushCells");
    }

    bool isProtectedEasySession() {
        return m_fields->isEasySession && (m_fields->safeProtected || g_safeModeEnabled);
    }

    bool init(GJGameLevel* level, bool dontCreateObjects) {
        sanitizePersistedLevelName(level);

        bool isEasy = false;
        if (isOfficialMainLevel(level)) {
            int const id = level->m_levelID.value();
            auto [it, inserted] = g_vanillaAudioMeta.try_emplace(id);
            if (inserted) {
                it->second.songIDs = level->m_songIDs;
                it->second.sfxIDs = level->m_sfxIDs;
            }

            if (g_modEnabled) {
                if (auto const* easy = EasyLevelRegistry::get().getForLevel(id)) {
                    level->m_levelString = easy->levelString;
                    m_fields->savedAudio = it->second;
                    if (easy->songIDs.has_value()) {
                        level->m_songIDs = *easy->songIDs;
                        m_fields->hadAudioOverride = true;
                    }
                    if (easy->sfxIDs.has_value()) {
                        level->m_sfxIDs = *easy->sfxIDs;
                        m_fields->hadAudioOverride = true;
                    }
                    isEasy = true;
                }
            }
        }

        m_fields->isEasySession = isEasy;
        m_fields->safeProtected = isEasy && g_safeModeEnabled;
        if (m_fields->safeProtected) {
            m_fields->snapshot = captureSnapshot(level);
        }

        return PlayLayer::init(level, dontCreateObjects);
    }

    int dtBumpCell(int cellX, int cellY, int percent) {
        if (isProtectedEasySession()) {
            return 0;
        }
        return PlayLayer::dtBumpCell(cellX, cellY, percent);
    }

    void dtFlushCells() {
        if (isProtectedEasySession()) {
            return;
        }
        PlayLayer::dtFlushCells();
    }

    void levelComplete() {
        PlayLayer::levelComplete();
        if (isProtectedEasySession()) {
            restoreSnapshot(m_level, m_fields->snapshot);
        }
    }

    void showNewBest(bool newReward, int orbs, int diamonds, bool demonKey, bool noRetry, bool noTitle) {
        if (isProtectedEasySession()) {
            // Always chain to original so geode.node-ids & Globed2 execute normally, with zero rewards
            PlayLayer::showNewBest(false, 0, 0, false, noRetry, noTitle);
            return;
        }
        PlayLayer::showNewBest(newReward, orbs, diamonds, demonKey, noRetry, noTitle);
    }

    void restoreSessionMutations() {
        if (isProtectedEasySession()) {
            restoreSnapshot(m_level, m_fields->snapshot);
        }
        if (m_fields->isEasySession && m_level) {
            if (m_fields->hadAudioOverride) {
                m_level->m_songIDs = m_fields->savedAudio.songIDs;
                m_level->m_sfxIDs = m_fields->savedAudio.sfxIDs;
            }
            // Clear transient levelString so official level reloads cleanly if setting changes
            m_level->m_levelString.clear();
        }
    }

    void onQuit() {
        restoreSessionMutations();
        PlayLayer::onQuit();
    }

    void onExit() {
        restoreSessionMutations();
        PlayLayer::onExit();
    }
};

namespace {

bool isCurrentlyInProtectedEasyPlayLayer() {
    if (!g_safeModeEnabled) {
        return false;
    }
    auto* pl = static_cast<EasyPlayLayer*>(PlayLayer::get());
    return pl != nullptr && pl->isProtectedEasySession();
}

bool shouldBlockStatSaveForLevel(GJGameLevel* level) {
    if (!g_safeModeEnabled) {
        return false;
    }
    if (isCurrentlyInProtectedEasyPlayLayer()) {
        return true;
    }
    return isReplacedOfficialLevel(level);
}

} // namespace

$on_mod(Loaded) {
    g_modEnabled = Mod::get()->getSettingValue<bool>("enabled");
    g_safeModeEnabled = Mod::get()->getSettingValue<bool>("safe-mode");
    g_showEasyTag = Mod::get()->getSettingValue<bool>("show-easy-tag");

    listenForSettingChanges<bool>("enabled", [](bool value) {
        g_modEnabled = value;
        invalidateCachedMainLevelStrings();
    });
    listenForSettingChanges<bool>("safe-mode", [](bool value) {
        g_safeModeEnabled = value;
    });
    listenForSettingChanges<bool>("show-easy-tag", [](bool value) {
        g_showEasyTag = value;
    });

    EasyLevelRegistry::get().reloadFromResources(Mod::get()->getResourcesDir());
}

// 1. Non-short-circuiting Post hook on LocalLevelManager::getMainLevelString:
//    Calls original first so every other mod in the chain runs and vanilla cache stays valid,
//    then substitutes the .gdlvl payload in the Post phase when enabled.
class $modify(EasyLocalLevelManager, LocalLevelManager) {
    static void onModify(auto& self) {
        checkPriority(
            self,
            self.setHookPriorityPost("LocalLevelManager::getMainLevelString", Priority::Late),
            "LocalLevelManager::getMainLevelString"
        );
    }

    std::string getMainLevelString(int id) {
        std::string result = LocalLevelManager::getMainLevelString(id);
        if (g_modEnabled) {
            if (auto const* easy = EasyLevelRegistry::get().getForLevel(id)) {
                return easy->levelString;
            }
        }
        return result;
    }
};

// 2. Non-short-circuiting Post hook on LevelTools::verifyLevelIntegrity:
//    Always calls original so mods like eclipse.eclipse-menu execute normally without being skipped.
class $modify(EasyLevelTools, LevelTools) {
    static void onModify(auto& self) {
        checkPriority(
            self,
            self.setHookPriorityPost("LevelTools::verifyLevelIntegrity", Priority::Late),
            "LevelTools::verifyLevelIntegrity"
        );
    }

    static bool verifyLevelIntegrity(std::string str, int id) {
        bool valid = LevelTools::verifyLevelIntegrity(std::move(str), id);
        if (g_modEnabled && EasyLevelRegistry::get().hasReplacement(id)) {
            return true;
        }
        return valid;
    }
};

// 3. Clean up any legacy persisted "[Easy]" suffix in GLM_01 without ever mutating m_levelName on GJGameLevel!
class $modify(EasyGameLevelManager, GameLevelManager) {
    GJGameLevel* getMainLevel(int levelID, bool dontGetLevelString) {
        GJGameLevel* level = GameLevelManager::getMainLevel(levelID, dontGetLevelString);
        if (!level) {
            return nullptr;
        }

        sanitizePersistedLevelName(level);

        if (g_modEnabled && !dontGetLevelString) {
            if (auto const* easy = EasyLevelRegistry::get().getForLevel(levelID)) {
                level->m_levelString = easy->levelString;
            }
        }
        return level;
    }
};

// 4. Visual-only "(Easy)" indicator on LevelPage using Geode Node IDs & geode::cocos::limitNodeSize.
//    Never mutates GJGameLevel::m_levelName and dynamically constrains the label to m_levelDisplay's bounds.
class $modify(EasyLevelPage, LevelPage) {
    static void onModify(auto& self) {
        checkPriority(
            self,
            self.setHookPriorityPost("LevelPage::updateDynamicPage", Priority::Late),
            "LevelPage::updateDynamicPage"
        );
    }

    void updateDynamicPage(GJGameLevel* level) {
        sanitizePersistedLevelName(level);
        LevelPage::updateDynamicPage(level);

        if (!g_modEnabled || !g_showEasyTag || !isReplacedOfficialLevel(level)) {
            return;
        }

        auto* nameLabel = typeinfo_cast<CCLabelBMFont*>(this->getChildByIDRecursive("level-name-label"));
        if (!nameLabel) {
            nameLabel = m_nameLabel;
        }
        if (!nameLabel) {
            return;
        }

        std::string const display = fmt::format("{}{}", level->m_levelName, kEasyTagSuffix);
        nameLabel->setString(display.c_str());

        // Compute real available width inside the LevelPage card container (m_levelDisplay)
        float availableWidth = 230.f;
        CCNode* container = m_levelDisplay;
        if (!container) {
            container = this->getChildByIDRecursive("scale-9-sprite");
        }
        if (CCNode* labelParent = nameLabel->getParent(); container && labelParent && container->getContentWidth() > 0.f) {
            constexpr float kHorizontalPadding = 20.f;
            CCPoint const rightWorld = container->convertToWorldSpace(
                ccp(container->getContentWidth() - kHorizontalPadding, 0.f)
            );
            CCPoint const leftWorld = container->convertToWorldSpace(
                ccp(kHorizontalPadding, 0.f)
            );
            float const rightInParent = labelParent->convertToNodeSpace(rightWorld).x;
            float const leftInParent = labelParent->convertToNodeSpace(leftWorld).x;
            float const labelX = nameLabel->getPositionX();
            float const anchorX = nameLabel->getAnchorPoint().x;

            if (anchorX < 0.25f) {
                availableWidth = rightInParent - labelX;
            } else if (anchorX > 0.75f) {
                availableWidth = labelX - leftInParent;
            } else {
                float const halfSpan = std::min(labelX - leftInParent, rightInParent - labelX);
                availableWidth = halfSpan * 2.f;
            }
        }

        availableWidth = std::max(availableWidth, 80.f);
        geode::cocos::limitNodeSize(nameLabel, { availableWidth, 32.f }, 0.85f, 0.2f);
    }
};

// 5. Safe Mode (Priority::First Pre): block stat/percentage persistence before downstream hooks (Globed2, etc.).
class $modify(EasyGJGameLevel, GJGameLevel) {
    static void onModify(auto& self) {
        checkPriority(self, self.setHookPriorityPre("GJGameLevel::savePercentage", Priority::First), "GJGameLevel::savePercentage");
        checkPriority(self, self.setHookPriorityPre("GJGameLevel::saveNewScore", Priority::First), "GJGameLevel::saveNewScore");
        checkPriority(self, self.setHookPriorityPre("GJGameLevel::storeNewLocalScore", Priority::First), "GJGameLevel::storeNewLocalScore");
    }

    void savePercentage(int percent, bool isPracticeMode, int clicks, int attempts, bool isChkValid) {
        if (shouldBlockStatSaveForLevel(this)) {
            return;
        }
        GJGameLevel::savePercentage(percent, isPracticeMode, clicks, attempts, isChkValid);
    }

    void saveNewScore(int value, int type, int ticks, int clicks, int coins, std::string inputs, bool save) {
        if (shouldBlockStatSaveForLevel(this)) {
            return;
        }
        GJGameLevel::saveNewScore(value, type, ticks, clicks, coins, std::move(inputs), save);
    }

    void storeNewLocalScore(int value, int type) {
        if (shouldBlockStatSaveForLevel(this)) {
            return;
        }
        GJGameLevel::storeNewLocalScore(value, type);
    }
};

// 6. Safe Mode (Priority::First Pre): block stars, demons, orbs, diamonds, and coins.
class $modify(EasyGameStatsManager, GameStatsManager) {
    static void onModify(auto& self) {
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::completedLevel", Priority::First), "GameStatsManager::completedLevel");
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::completedStarLevel", Priority::First), "GameStatsManager::completedStarLevel");
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::completedDemonLevel", Priority::First), "GameStatsManager::completedDemonLevel");
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::awardCurrencyForLevel", Priority::First), "GameStatsManager::awardCurrencyForLevel");
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::awardDiamondsForLevel", Priority::First), "GameStatsManager::awardDiamondsForLevel");
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::checkCoinAchievement", Priority::First), "GameStatsManager::checkCoinAchievement");
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::storeSecretCoin", Priority::First), "GameStatsManager::storeSecretCoin");
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::storeUserCoin", Priority::First), "GameStatsManager::storeUserCoin");
        checkPriority(self, self.setHookPriorityPre("GameStatsManager::verifyUserCoins", Priority::First), "GameStatsManager::verifyUserCoins");
    }

    void completedLevel(GJGameLevel* level) {
        if (shouldBlockStatSaveForLevel(level)) {
            return;
        }
        GameStatsManager::completedLevel(level);
    }

    void completedStarLevel(GJGameLevel* level) {
        if (shouldBlockStatSaveForLevel(level)) {
            return;
        }
        GameStatsManager::completedStarLevel(level);
    }

    void completedDemonLevel(GJGameLevel* level) {
        if (shouldBlockStatSaveForLevel(level)) {
            return;
        }
        GameStatsManager::completedDemonLevel(level);
    }

    int awardCurrencyForLevel(GJGameLevel* level) {
        if (shouldBlockStatSaveForLevel(level)) {
            return 0;
        }
        return GameStatsManager::awardCurrencyForLevel(level);
    }

    int awardDiamondsForLevel(GJGameLevel* level) {
        if (shouldBlockStatSaveForLevel(level)) {
            return 0;
        }
        return GameStatsManager::awardDiamondsForLevel(level);
    }

    void checkCoinAchievement(GJGameLevel* level) {
        if (shouldBlockStatSaveForLevel(level)) {
            return;
        }
        GameStatsManager::checkCoinAchievement(level);
    }

    void storeSecretCoin(char const* key) {
        if (isCurrentlyInProtectedEasyPlayLayer()) {
            return;
        }
        GameStatsManager::storeSecretCoin(key);
    }

    void storeUserCoin(char const* key) {
        if (isCurrentlyInProtectedEasyPlayLayer()) {
            return;
        }
        GameStatsManager::storeUserCoin(key);
    }

    void verifyUserCoins() {
        if (isCurrentlyInProtectedEasyPlayLayer()) {
            return;
        }
        GameStatsManager::verifyUserCoins();
    }
};
